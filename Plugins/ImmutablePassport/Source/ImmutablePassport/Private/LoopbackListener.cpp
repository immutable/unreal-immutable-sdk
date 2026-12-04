#include "LoopbackListener.h"

#if !PLATFORM_ANDROID && !PLATFORM_APPLE
#include "Interfaces/IPv4/IPv4Address.h"
#include "ImmutablePassportCore/Url.h"
#include "Misc/Paths.h"
#include "SocketSubsystem.h"
#include "Sockets.h"
#include "UnrealPorts.h"

namespace ImmutablePassportPlatform
{
namespace
{
constexpr int32 kMaxRequestBytes = 8192;
constexpr int32 kMaxClients = 8;
constexpr double kClientTimeoutSeconds = 5.0;
// No external resources, no script. Referrer-Policy keeps the authorization code out of any later request.
const TCHAR* kDonePage = TEXT("<!doctype html><meta charset=utf-8><title>Signed in</title><p>You can close this tab and return to the game.");
} // namespace

FLoopbackListener::~FLoopbackListener()
{
	Stop();
}

FString FLoopbackListener::Start(int32 InPort, const FString& InPath, double TimeoutSeconds, TFunction<void(const FString&)> InOnRedirect, TFunction<void()> InOnTimeout)
{
	Stop();
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	if (!Sockets)
	{
		return TEXT("no socket subsystem");
	}
	FSocket* Socket = Sockets->CreateSocket(NAME_Stream, TEXT("ImmutablePassportLoopback"), false);
	if (!Socket)
	{
		return TEXT("could not create a socket");
	}
	TSharedRef<FInternetAddr> Address = Sockets->CreateInternetAddr();
	Address->SetIp(FIPv4Address(127, 0, 0, 1).Value);
	Address->SetPort(InPort);
	// SO_REUSEADDR stays off: on Windows it would let another process bind the same port and read the redirect.
	Socket->SetReuseAddr(false);
	Socket->SetNonBlocking(true);
	if (!Socket->Bind(*Address) || !Socket->Listen(kMaxClients))
	{
		Sockets->DestroySocket(Socket);
		return FString::Printf(TEXT("could not listen on 127.0.0.1:%d (is another copy of the game running?)"), InPort);
	}
	Listener = Socket;
	Port = InPort;
	Path = InPath;
	Deadline = FPlatformTime::Seconds() + TimeoutSeconds;
	OnRedirect = MoveTemp(InOnRedirect);
	OnTimeout = MoveTemp(InOnTimeout);
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateSP(this, &FLoopbackListener::Tick), 0.05f);
	return FString();
}

void FLoopbackListener::Stop()
{
	if (TickHandle.IsValid())
	{
		FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
		TickHandle.Reset();
	}
	ISocketSubsystem* Sockets = ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM);
	for (FClient& Client : Clients)
	{
		if (Sockets)
		{
			Sockets->DestroySocket(Client.Socket);
		}
	}
	Clients.Reset();
	if (Listener && Sockets)
	{
		Sockets->DestroySocket(Listener);
	}
	Listener = nullptr;
}

void FLoopbackListener::Reply(FSocket* Socket, int32 Status, const TCHAR* Reason, const FString& Body)
{
	const FTCHARToUTF8 Utf8Body(*Body);
	const FString Head = FString::Printf(
		TEXT("HTTP/1.1 %d %s\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %d\r\nCache-Control: no-store\r\nReferrer-Policy: no-referrer\r\nConnection: close\r\n\r\n"),
		Status, Reason, Utf8Body.Length());
	const FTCHARToUTF8 Utf8Head(*Head);
	int32 Sent = 0;
	Socket->Send(reinterpret_cast<const uint8*>(Utf8Head.Get()), Utf8Head.Length(), Sent);
	Socket->Send(reinterpret_cast<const uint8*>(Utf8Body.Get()), Utf8Body.Length(), Sent);
}

bool FLoopbackListener::Service(FClient& Client)
{
	uint32 Pending = 0;
	while (Client.Socket->HasPendingData(Pending) && Pending > 0 && Client.Raw.Len() < kMaxRequestBytes)
	{
		uint8 Buffer[1024];
		int32 Read = 0;
		if (!Client.Socket->Recv(Buffer, FMath::Min<int32>(sizeof(Buffer), kMaxRequestBytes - Client.Raw.Len()), Read) || Read <= 0)
		{
			break;
		}
		for (int32 i = 0; i < Read; ++i)
		{
			Client.Raw.AppendChar(static_cast<TCHAR>(Buffer[i]));
		}
	}

	const std::vector<std::string> Hosts = {
		std::string("127.0.0.1:") + std::to_string(Port), std::string("localhost:") + std::to_string(Port)};
	std::string Target;
	switch (imtbl::passport::ParseLoopbackRequest(ToStd(Client.Raw), Hosts, &Target))
	{
	case imtbl::passport::LoopbackParse::kNeedMore:
		return FPlatformTime::Seconds() - Client.Accepted > kClientTimeoutSeconds;
	case imtbl::passport::LoopbackParse::kReject:
		Reply(Client.Socket, 400, TEXT("Bad Request"), FString());
		return true;
	case imtbl::passport::LoopbackParse::kOk:
		break;
	}
	const FString TargetString = FromStd(Target);
	FString TargetPath = TargetString, Query;
	TargetString.Split(TEXT("?"), &TargetPath, &Query);
	if (TargetPath != Path)
	{
		Reply(Client.Socket, 404, TEXT("Not Found"), FString());  // favicon.ico and friends
		return true;
	}
	Reply(Client.Socket, 200, TEXT("OK"), kDonePage);
	if (OnRedirect)
	{
		// The listener stays up: the core decides whether this was the real redirect (state), and the caller stops us.
		OnRedirect(FString::Printf(TEXT("http://127.0.0.1:%d%s"), Port, *TargetString));
	}
	return true;
}

bool FLoopbackListener::Tick(float)
{
	// A callback below may drop the last outside reference (CloseLoginPage); stay alive until we return.
	const TSharedRef<FLoopbackListener> Keep = AsShared();
	if (FPlatformTime::Seconds() > Deadline)
	{
		TFunction<void()> Notify = MoveTemp(OnTimeout);
		Stop();
		if (Notify)
		{
			Notify();
		}
		return false;
	}
	bool bPending = false;
	while (Listener && Listener->HasPendingConnection(bPending) && bPending)
	{
		FSocket* Accepted = Listener->Accept(TEXT("ImmutablePassportLoopbackClient"));
		if (!Accepted)
		{
			break;
		}
		if (Clients.Num() >= kMaxClients)
		{
			ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Accepted);
			continue;
		}
		Accepted->SetNonBlocking(true);
		FClient& Client = Clients.AddDefaulted_GetRef();
		Client.Socket = Accepted;
		Client.Accepted = FPlatformTime::Seconds();
	}
	for (int32 i = Clients.Num() - 1; i >= 0; --i)
	{
		const bool bDone = Service(Clients[i]);
		if (!Listener || !Clients.IsValidIndex(i))
		{
			return false;  // OnRedirect stopped us
		}
		if (bDone)
		{
			ISocketSubsystem::Get(PLATFORM_SOCKETSUBSYSTEM)->DestroySocket(Clients[i].Socket);
			Clients.RemoveAt(i);
		}
	}
	return true;
}
} // namespace ImmutablePassportPlatform
#endif
