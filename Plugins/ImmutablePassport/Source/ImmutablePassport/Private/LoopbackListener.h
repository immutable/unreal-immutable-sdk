#pragma once

#include "CoreMinimal.h"

#if !PLATFORM_ANDROID && !PLATFORM_APPLE
#include "Containers/Ticker.h"

class FSocket;

namespace ImmutablePassportPlatform
{
/**
 * One-shot HTTP listener on 127.0.0.1 for the sign-in redirect (RFC 8252 section 7.3), for desktop and any platform
 * that has a system browser but no custom-scheme handling. Polled from the game thread, so no threads and no locks.
 *
 * Hardening: loopback address only, no address reuse (Windows would let another process share the port), a GET for the
 * exact redirect path with a loopback Host header (DNS rebinding), 8 KiB and 5 s per connection, at most 8
 * connections. A request that is not the redirect gets 404 and is never forwarded. The core still checks `state`, so
 * a local process that does hit the port cannot complete or cancel a login.
 */
class FLoopbackListener : public TSharedFromThis<FLoopbackListener>
{
public:
	~FLoopbackListener();

	/** Returns an empty string on success, otherwise why it could not listen (usually: the port is in use). */
	FString Start(int32 InPort, const FString& InPath, double TimeoutSeconds, TFunction<void(const FString&)> InOnRedirect, TFunction<void()> InOnTimeout);
	void Stop();

private:
	struct FClient
	{
		FSocket* Socket = nullptr;
		FString Raw;  // request bytes as Latin-1: only ASCII is accepted anyway
		double Accepted = 0.0;
	};

	bool Tick(float DeltaTime);
	/** True when the connection is finished and should be closed. */
	bool Service(FClient& Client);
	static void Reply(FSocket* Socket, int32 Status, const TCHAR* Reason, const FString& Body);

	FSocket* Listener = nullptr;
	TArray<FClient> Clients;
	FTSTicker::FDelegateHandle TickHandle;
	int32 Port = 0;
	FString Path;
	double Deadline = 0.0;
	TFunction<void(const FString&)> OnRedirect;
	TFunction<void()> OnTimeout;
};
} // namespace ImmutablePassportPlatform
#endif
