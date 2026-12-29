#include "DataPlot.h"

#include "Async/Async.h"
#include "DataPlotHost.h"
#include "Modules/ModuleManager.h"

namespace
{
	/** Only touched on the game thread. */
	TUniquePtr<FDataPlotHost> DataPlotHost;

	/** Now on the game thread, and otherwise with one of its next frames. */
	void OnGameThread(TFunction<void()> Call)
	{
		if (IsInGameThread()) Call();
		else AsyncTask(ENamedThreads::GameThread, MoveTemp(Call));
	}

	void WithClient(TFunction<void(dataplot::Client&)> Call)
	{
		OnGameThread([Call = MoveTemp(Call)]
		{
			if (DataPlotHost.IsValid()) Call(DataPlotHost->GetClient());
			else UE_LOG(LogDataPlot, Warning, TEXT("call UDataPlot::Initialize first"));
		});
	}

	dataplot::Value ReadProperties(const FDataPlotProperties& Properties)
	{
		bool bIsValid = false;
		return dataplot::Value::Read(FDataPlotHost::ToUtf8(Properties.ToJson()), bIsValid);
	}

	/** An event as things are now, on whichever thread. */
	dataplot::Moment MakeMoment(const FString& Name, const FDataPlotProperties& Properties)
	{
		dataplot::Moment What;
		What.Name = FDataPlotHost::ToUtf8(Name);
		What.Time = (FDateTime::UtcNow() - FDateTime(1970, 1, 1)).GetTicks() / ETimespan::TicksPerMillisecond;
		What.Properties = ReadProperties(Properties);
		return What;
	}

	FString JsonOf(const dataplot::Value& Any)
	{
		return FDataPlotHost::FromUtf8(Any.Write());
	}
}

class FDataPlotModule final : public IModuleInterface
{
public:
	virtual void ShutdownModule() override { DataPlotHost.Reset(); }
};

IMPLEMENT_MODULE(FDataPlotModule, DataPlot)

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, const FString& Value)
{
	Values.Add(Name, JsonOf(dataplot::Value(FDataPlotHost::ToUtf8(Value))));
	return *this;
}

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, const TCHAR* Value)
{
	return Set(Name, FString(Value));
}

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, const FText& Value)
{
	return Set(Name, Value.ToString());
}

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, FName Value)
{
	return Set(Name, Value.ToString());
}

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, bool Value)
{
	Values.Add(Name, Value ? TEXT("true") : TEXT("false"));
	return *this;
}

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, int32 Value)
{
	return Set(Name, static_cast<int64>(Value));
}

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, int64 Value)
{
	Values.Add(Name, JsonOf(dataplot::Value(static_cast<std::int64_t>(Value))));
	return *this;
}

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, float Value)
{
	// As it reads, and not as the double closest to it.
	return Set(Name, FMath::IsFinite(Value) ? FCString::Atod(*FString::Printf(TEXT("%.7g"), Value)) : static_cast<double>(Value));
}

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, double Value)
{
	Values.Add(Name, JsonOf(dataplot::Value(Value)));
	return *this;
}

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, const TArray<FString>& Value)
{
	dataplot::Value Items = dataplot::Value::List();
	for (const FString& Item : Value) Items.Add(dataplot::Value(FDataPlotHost::ToUtf8(Item)));
	Values.Add(Name, JsonOf(Items));
	return *this;
}

FDataPlotProperties& FDataPlotProperties::Set(const FString& Name, const FDataPlotProperties& Value)
{
	// First, as somebody may put properties in themselves.
	const FString Json = Value.ToJson();
	Values.Add(Name, Json);
	return *this;
}

FString FDataPlotProperties::ToJson() const
{
	FString Json = TEXT("{");
	for (const auto& Property : Values)
	{
		if (Json.Len() > 1) Json += TEXT(",");
		Json += JsonOf(dataplot::Value(FDataPlotHost::ToUtf8(Property.Key))) + TEXT(":") + Property.Value;
	}
	return Json + TEXT("}");
}

void UDataPlot::Initialize(const FString& ApiKey, const FString& Host)
{
	FDataPlotOptions Options;
	Options.ApiKey = ApiKey;
	Options.Host = Host;
	InitializeWithOptions(Options);
}

void UDataPlot::InitializeWithOptions(const FDataPlotOptions& Options)
{
	dataplot::Options Settings;
	Settings.ApiKey = FDataPlotHost::ToUtf8(Options.ApiKey);
	Settings.Address = FDataPlotHost::ToUtf8(Options.Host);
	if (Options.Policy == EDataPlotPolicy::Eu) Settings.Own = dataplot::Policy::Eu();
	else if (Options.Policy == EDataPlotPolicy::Balanced) Settings.Own = dataplot::Policy::Balanced();
	if (Options.bRequireConsent) Settings.Own.Consent = true;
	for (const FString& Name : Options.Blocked) Settings.Own.Blocked.push_back(FDataPlotHost::ToUtf8(Name));
	Settings.RemotePolicy = Options.bRemotePolicy;
	Settings.Context = ReadProperties(Options.Context);
	Settings.FlushAt = Options.FlushAt;
	Settings.FlushInterval = static_cast<double>(Options.FlushInterval);
	Settings.MaxQueueSize = Options.MaxQueueSize;
	Settings.Timeout = Options.Timeout;
	Settings.Debug = Options.bDebug;
	OnGameThread([Settings]
	{
		// In the editor it lives on from one play session to the next.
		if (DataPlotHost.IsValid()) DataPlotHost->GetClient().Configure(Settings);
		else DataPlotHost = MakeUnique<FDataPlotHost>(Settings);
	});
}

void UDataPlot::Track(const FString& Event, const FDataPlotProperties& Properties)
{
	WithClient([What = MakeMoment(Event, Properties)](dataplot::Client& Client) { Client.Track(What); });
}

void UDataPlot::TrackNamed(const FString& Name, const FString& Id, const FString& Description, const FDataPlotProperties& Properties)
{
	dataplot::Moment What = MakeMoment(Id, Properties);
	What.Title = FDataPlotHost::ToUtf8(Name);
	What.Description = FDataPlotHost::ToUtf8(Description);
	WithClient([What](dataplot::Client& Client) { Client.Track(What); });
}

void UDataPlot::Screen(const FString& Name, const FDataPlotProperties& Properties)
{
	FDataPlotProperties All = Properties;
	All.Set(TEXT("screen"), Name);
	dataplot::Moment What = MakeMoment(TEXT("screen_viewed"), All);
	What.Title = "Screen viewed";
	WithClient([What](dataplot::Client& Client) { Client.Track(What); });
}

void UDataPlot::Identify(const FString& UserId, const FDataPlotProperties& Traits)
{
	WithClient([Id = FDataPlotHost::ToUtf8(UserId), What = MakeMoment(FString(), Traits)](dataplot::Client& Client)
	{
		Client.Identify(Id, What);
	});
}

void UDataPlot::Group(const FString& GroupId, const FDataPlotProperties& Traits)
{
	WithClient([Id = FDataPlotHost::ToUtf8(GroupId), What = MakeMoment(FString(), Traits)](dataplot::Client& Client)
	{
		Client.Group(Id, What);
	});
}

void UDataPlot::Reset()
{
	WithClient([](dataplot::Client& Client) { Client.Reset(); });
}

void UDataPlot::OnConsentNeeded(TFunction<void()> Callback)
{
	WithClient([Callback = MoveTemp(Callback)](dataplot::Client& Client)
	{
		Client.OnConsentNeeded([Callback] { Callback(); });
	});
}

void UDataPlot::BindConsentNeeded(FDataPlotCallback Callback)
{
	OnConsentNeeded([Callback] { Callback.ExecuteIfBound(); });
}

void UDataPlot::GrantConsent()
{
	WithClient([](dataplot::Client& Client) { Client.GrantConsent(); });
}

void UDataPlot::DenyConsent()
{
	WithClient([](dataplot::Client& Client) { Client.DenyConsent(); });
}

EDataPlotConsent UDataPlot::GetConsent()
{
	if (!DataPlotHost.IsValid()) return EDataPlotConsent::Unknown;
	// In the same order.
	return static_cast<EDataPlotConsent>(DataPlotHost->GetClient().GetConsent());
}

void UDataPlot::OptOut()
{
	WithClient([](dataplot::Client& Client) { Client.OptOut(); });
}

void UDataPlot::OptIn()
{
	WithClient([](dataplot::Client& Client) { Client.OptIn(); });
}

bool UDataPlot::HasOptedOut()
{
	return DataPlotHost.IsValid() && DataPlotHost->GetClient().HasOptedOut();
}

void UDataPlot::Flush(TFunction<void()> Done)
{
	WithClient([Done = MoveTemp(Done)](dataplot::Client& Client)
	{
		Client.Flush([Done] { if (Done) Done(); });
	});
}

void UDataPlot::Flush()
{
	Flush(TFunction<void()>());
}

void UDataPlot::Shutdown(TFunction<void()> Done)
{
	WithClient([Done = MoveTemp(Done)](dataplot::Client& Client)
	{
		Client.Shutdown([Done] { if (Done) Done(); });
	});
}

void UDataPlot::SetText(FDataPlotProperties& Properties, const FString& Name, const FString& Value)
{
	Properties.Set(Name, Value);
}

void UDataPlot::SetInteger(FDataPlotProperties& Properties, const FString& Name, int32 Value)
{
	Properties.Set(Name, Value);
}

void UDataPlot::SetNumber(FDataPlotProperties& Properties, const FString& Name, float Value)
{
	Properties.Set(Name, Value);
}

void UDataPlot::SetBoolean(FDataPlotProperties& Properties, const FString& Name, bool Value)
{
	Properties.Set(Name, Value);
}
