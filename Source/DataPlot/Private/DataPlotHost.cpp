#include "DataPlotHost.h"

#include "GeneralProjectSettings.h"
#include "GenericPlatform/GenericApplication.h"
#include "HAL/FileManager.h"
#include "HAL/PlatformMemory.h"
#include "HAL/PlatformMisc.h"
#include "HAL/PlatformTime.h"
#include "HttpModule.h"
#include "Interfaces/IHttpRequest.h"
#include "Interfaces/IHttpResponse.h"
#include "Internationalization/Culture.h"
#include "Internationalization/Internationalization.h"
#include "Misc/CoreDelegates.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

DEFINE_LOG_CATEGORY(LogDataPlot);

namespace
{
	const char* PlatformId()
	{
#if PLATFORM_WINDOWS
		return "windows";
#elif PLATFORM_MAC
		return "macos";
#elif PLATFORM_IOS
		return "ios";
#elif PLATFORM_ANDROID
		return "android";
#elif PLATFORM_LINUX
		return "linux";
#else
		return "console";
#endif
	}

	void SetIfKnown(dataplot::Value& Facts, const char* Name, const FString& Text)
	{
		if (!Text.IsEmpty()) Facts.Set(Name, FDataPlotHost::ToUtf8(Text));
	}
}

FDataPlotHost::FDataPlotHost(const dataplot::Options& Settings) : Alive(MakeShared<bool>(true))
{
	Client = MakeUnique<dataplot::Client>(*this, Settings, PlatformId());
	TickHandle = FTSTicker::GetCoreTicker().AddTicker(FTickerDelegate::CreateRaw(this, &FDataPlotHost::Tick));
	// The system may stop a game in the background at any moment. What is not sent by then is sent the next time.
	BackgroundHandle = FCoreDelegates::ApplicationWillEnterBackgroundDelegate.AddRaw(this, &FDataPlotHost::Save);
	ExitHandle = FCoreDelegates::OnPreExit.AddRaw(this, &FDataPlotHost::Save);
}

FDataPlotHost::~FDataPlotHost()
{
	FTSTicker::GetCoreTicker().RemoveTicker(TickHandle);
	FCoreDelegates::ApplicationWillEnterBackgroundDelegate.Remove(BackgroundHandle);
	FCoreDelegates::OnPreExit.Remove(ExitHandle);
}

std::string FDataPlotHost::ToUtf8(const FString& Text)
{
	const FTCHARToUTF8 Bytes(*Text);
	return std::string(reinterpret_cast<const char*>(Bytes.Get()), static_cast<std::size_t>(Bytes.Length()));
}

FString FDataPlotHost::FromUtf8(const std::string& Text)
{
	return FString(UTF8_TO_TCHAR(Text.c_str()));
}

bool FDataPlotHost::Tick(float)
{
	Client->Tick();
	return true;
}

void FDataPlotHost::Save()
{
	Client->Save();
}

double FDataPlotHost::Now() const
{
	return FPlatformTime::Seconds();
}

std::int64_t FDataPlotHost::Clock() const
{
	return (FDateTime::UtcNow() - FDateTime(1970, 1, 1)).GetTicks() / ETimespan::TicksPerMillisecond;
}

std::string FDataPlotHost::NewId()
{
	return ToUtf8(FGuid::NewGuid().ToString(EGuidFormats::DigitsWithHyphens).ToLower());
}

void FDataPlotHost::Send(const dataplot::Request& Message, std::function<void(const dataplot::Response&)> Answer)
{
	const auto Request = FHttpModule::Get().CreateRequest();
	Request->SetURL(FromUtf8(Message.Url));
	Request->SetVerb(Message.Body.empty() ? TEXT("GET") : TEXT("POST"));
	Request->SetHeader(TEXT("Authorization"), TEXT("Bearer ") + FromUtf8(Message.ApiKey));
	Request->SetTimeout(static_cast<float>(Message.Timeout));
	if (!Message.Body.empty())
	{
		Request->SetHeader(TEXT("Content-Type"), TEXT("application/json"));
		TArray<uint8> Body;
		Body.Append(reinterpret_cast<const uint8*>(Message.Body.data()), static_cast<int32>(Message.Body.size()));
		Request->SetContent(Body);
	}
	// Called on the game thread.
	Request->OnProcessRequestComplete().BindLambda(
		[Answer = MoveTemp(Answer), Living = TWeakPtr<bool>(Alive)](FHttpRequestPtr, FHttpResponsePtr Reply, bool bIsConnected)
		{
			if (!Living.IsValid()) return;
			dataplot::Response Result;
			if (bIsConnected && Reply.IsValid())
			{
				Result.Status = Reply->GetResponseCode();
				Result.Body = ToUtf8(Reply->GetContentAsString());
				Result.RetryAfter = ToUtf8(Reply->GetHeader(TEXT("Retry-After")));
			}
			Answer(Result);
		});
	// If it cannot even start, the engine still calls back, without a reply.
	Request->ProcessRequest();
}

FString FDataPlotHost::PathOf(const std::string& Key) const
{
	return FPaths::Combine(FPaths::ProjectSavedDir(), TEXT("DataPlot"), FromUtf8(Key));
}

std::string FDataPlotHost::Read(const std::string& Key)
{
	FString Text;
	const FString Path = PathOf(Key);
	if (!FPaths::FileExists(Path) || !FFileHelper::LoadFileToString(Text, *Path)) return std::string();
	return ToUtf8(Text);
}

void FDataPlotHost::Write(const std::string& Key, const std::string& Text)
{
	const FString Path = PathOf(Key);
	if (Text.empty())
	{
		IFileManager::Get().Delete(*Path, false, false, true);
		return;
	}
	// At once, so a crash leaves the old one or the new one and never half of it.
	const FString New = Path + TEXT(".new");
	const bool bIsWritten = FFileHelper::SaveStringToFile(FromUtf8(Text), *New, FFileHelper::EEncodingOptions::ForceUTF8WithoutBOM) &&
		IFileManager::Get().Move(*Path, *New);
	if (!bIsWritten) UE_LOG(LogDataPlot, Warning, TEXT("could not write %s"), *Path);
}

/** What the engine can tell without asking for permission. It never reads a device or advertising ID. */
dataplot::Value FDataPlotHost::Facts()
{
	dataplot::Value Facts = dataplot::Value::Object();
	const FString Model = FPlatformMisc::GetDeviceMakeAndModel();
#if PLATFORM_DESKTOP
	Facts.Set("device_type", "desktop");
#elif PLATFORM_IOS
	const bool bIsTablet = Model.StartsWith(TEXT("iPad"));
	Facts.Set("device_type", bIsTablet ? "tablet" : "phone");
	Facts.Set("os_name", bIsTablet ? "iPadOS" : "iOS");
#elif !PLATFORM_ANDROID
	Facts.Set("device_type", "console");
#endif
#if PLATFORM_WINDOWS
	Facts.Set("os_name", "Windows");
#elif PLATFORM_MAC
	Facts.Set("os_name", "macOS");
#elif PLATFORM_ANDROID
	Facts.Set("os_name", "Android");
#elif PLATFORM_LINUX
	Facts.Set("os_name", "Linux");
#endif
	SetIfKnown(Facts, "os_version", FPlatformMisc::GetOSVersion());
	SetIfKnown(Facts, "device_model", Model);
	SetIfKnown(Facts, "language", FInternationalization::Get().GetCurrentCulture()->GetName());
	SetIfKnown(Facts, "timezone", FPlatformMisc::GetTimeZoneId());
	FDisplayMetrics Display;
	FDisplayMetrics::RebuildDisplayMetrics(Display);
	if (Display.PrimaryDisplayWidth > 0)
	{
		Facts.Set("screen_width", static_cast<int>(Display.PrimaryDisplayWidth));
		Facts.Set("screen_height", static_cast<int>(Display.PrimaryDisplayHeight));
	}
	Facts.Set("cpu_cores", static_cast<int>(FPlatformMisc::NumberOfCores()));
	Facts.Set("memory_gb", static_cast<int>(FPlatformMemory::GetConstants().TotalPhysicalGB));
	// About the game and not the person, so no policy has to allow it.
	SetIfKnown(Facts, "app_version", GetDefault<UGeneralProjectSettings>()->ProjectVersion);
	return Facts;
}

void FDataPlotHost::Log(const std::string& Message)
{
	UE_LOG(LogDataPlot, Log, TEXT("%s"), *FromUtf8(Message));
}
