#pragma once

#include "CoreMinimal.h"
#include "ImmutablePassportCore/Ports.h"

namespace ImmutablePassportPlatform
{
#if PLATFORM_APPLE
// Implemented in ApplePlatform.mm (Security.framework, CommonCrypto).
bool AppleRandom(std::uint8_t* Out, std::size_t Len);
void AppleSha256(const std::uint8_t* Data, std::size_t Len, std::uint8_t Out[32]);
bool AppleKeychainGet(const std::string& Key, std::string* Out);
bool AppleKeychainSet(const std::string& Key, const std::string& Value);
bool AppleKeychainErase(const std::string& Key);
// ASWebAuthenticationSession (custom-scheme callback only). Done(url, cancelled) runs on the main thread:
// url is the callback URL, or empty with cancelled=true when the player dismissed the sheet. False if it could not start.
bool AppleStartLoginSession(const std::string& Url, const std::string& CallbackScheme, std::function<void(std::string, bool)> Done);
#endif

#if PLATFORM_ANDROID
// Implemented in AndroidPlatform.cpp (JNI to PassportKeystore / PassportBrowser).
bool AndroidKeystoreGet(const std::string& Key, std::string* Out);
bool AndroidKeystoreSet(const std::string& Key, const std::string& Value);
bool AndroidKeystoreErase(const std::string& Key);
bool AndroidOpenLoginBrowser(const std::string& Url);
#endif

// Where platform code delivers a redirect or an abandoned login (Android only; a no-op elsewhere).
namespace ImmutablePassportPlatform { void SetRedirectTarget(class UImmutablePassportSubsystem* Target); }

inline FString FromStd(const std::string& S) { return FString(UTF8_TO_TCHAR(S.c_str())); }
inline std::string ToStd(const FString& S) { return std::string(TCHAR_TO_UTF8(*S)); }

class FUnrealClock final : public imtbl::passport::IClock
{
public:
	std::int64_t NowUnixSeconds() const override;
};

/** OS CSPRNG. Fails (returns false) rather than fall back to a weaker source. */
class FUnrealRandom final : public imtbl::passport::IRandom
{
public:
	bool Fill(std::uint8_t* Out, std::size_t Len) override;
};

/** CommonCrypto (Apple), BCrypt (Windows) or OpenSSL (Android, Linux). No hand-rolled code. */
class FUnrealHasher final : public imtbl::passport::IHasher
{
public:
	std::array<std::uint8_t, 32> Sha256(const std::uint8_t* Data, std::size_t Len) override;
};

/**
 * Keychain on Apple, Android Keystore on Android, DPAPI on Windows. Every other platform fails closed: Get/Set/Erase
 * return false, so login fails instead of writing the refresh token somewhere unprotected.
 */
class FUnrealSecureStore final : public imtbl::passport::ISecureStore
{
public:
	bool Get(const std::string& Key, std::string* Out) override;
	bool Set(const std::string& Key, const std::string& Value) override;
	bool Erase(const std::string& Key) override;
};

/** Runs callbacks on the game thread after a delay (FTSTicker). */
class FUnrealScheduler final : public imtbl::passport::IScheduler
{
public:
	void After(double Seconds, std::function<void()> Fn) override;
};

class FUnrealHttpClient final : public imtbl::passport::IHttpClient
{
public:
	void Send(imtbl::passport::HttpRequest Request, std::function<void(imtbl::passport::HttpResponse)> Done) override;
};

/**
 * Opens the sign-in page. Returns an empty string on success, otherwise why it could not.
 * Android: a Custom Tab; the redirect comes back through PassportRedirectActivity, not these callbacks.
 * Apple: the system sign-in sheet; exactly one of OnRedirect / OnAbandoned runs, on the game thread.
 * Elsewhere: the default browser; the app forwards the redirect to HandleRedirect itself.
 */
FString OpenLoginPage(const FString& Url, const FString& RedirectUri, TFunction<void(const FString&)> OnRedirect, TFunction<void()> OnAbandoned);
} // namespace ImmutablePassportPlatform
