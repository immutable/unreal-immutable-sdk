#include "AudienceSampleLogTap.h"

#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"

namespace
{
// The panel drains every quarter second, so this only guards a panel that stopped draining.
constexpr int32 MaxBufferedLines = 2000;
}  // namespace

FAudienceSampleLogTap::FAudienceSampleLogTap()
{
	if (GLog)
	{
		GLog->AddOutputDevice(this);
	}
}

FAudienceSampleLogTap::~FAudienceSampleLogTap()
{
	if (GLog)
	{
		GLog->RemoveOutputDevice(this);
	}
}

void FAudienceSampleLogTap::Drain(TArray<FLine>& Out)
{
	FScopeLock Lock(&Mutex);
	Out.Append(MoveTemp(Lines));
	Lines.Reset();
}

void FAudienceSampleLogTap::Serialize(const TCHAR* Message, ELogVerbosity::Type Verbosity, const FName& Category)
{
	static const FName SdkCategory(TEXT("LogImmutableAudience"));
	if (Category != SdkCategory)
	{
		return;
	}
	FScopeLock Lock(&Mutex);
	if (Lines.Num() >= MaxBufferedLines)
	{
		return;
	}
	FLine& Line = Lines.AddDefaulted_GetRef();
	Line.Verbosity = Verbosity;
	Line.Category = Category;
	Line.Text = Message;
}
