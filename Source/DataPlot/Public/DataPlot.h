#pragma once

#include "CoreMinimal.h"
#include "Kismet/BlueprintFunctionLibrary.h"

#include "DataPlot.generated.h"

/** Says more about an event, a person or a group: `FDataPlotProperties().Set(TEXT("level"), 3)`. */
USTRUCT(BlueprintType)
struct DATAPLOT_API FDataPlotProperties
{
	GENERATED_BODY()

	FDataPlotProperties& Set(const FString& Name, const FString& Value);
	FDataPlotProperties& Set(const FString& Name, const TCHAR* Value);
	FDataPlotProperties& Set(const FString& Name, const FText& Value);
	FDataPlotProperties& Set(const FString& Name, FName Value);
	FDataPlotProperties& Set(const FString& Name, bool Value);
	FDataPlotProperties& Set(const FString& Name, int32 Value);
	FDataPlotProperties& Set(const FString& Name, int64 Value);
	FDataPlotProperties& Set(const FString& Name, float Value);
	FDataPlotProperties& Set(const FString& Name, double Value);
	FDataPlotProperties& Set(const FString& Name, const TArray<FString>& Value);
	/** Properties inside a property, at most five deep. */
	FDataPlotProperties& Set(const FString& Name, const FDataPlotProperties& Value);

	/** All of them as a JSON object. */
	FString ToJson() const;

private:
	/** The value of each name, as JSON. */
	UPROPERTY()
	TMap<FString, FString> Values;
};

/** How much may be collected. The stricter of this and the project's policy always applies. */
UENUM(BlueprintType)
enum class EDataPlotPolicy : uint8
{
	/** What the project in DataPlot allows. */
	Project,
	/** Made for the GDPR and the ePrivacy rules: ask first, then collect little. */
	Eu UMETA(DisplayName = "EU"),
	/** What a project has until somebody chooses. */
	Balanced,
};

/** Whether somebody has to be asked, and what they answered. Nothing is stored or sent while it is `Needed`. */
UENUM(BlueprintType)
enum class EDataPlotConsent : uint8
{
	/** The policy has not arrived yet. */
	Unknown,
	NotNeeded,
	Needed,
	Granted,
	Denied,
};

/** Options. Only the key and the host are required. */
USTRUCT(BlueprintType)
struct DATAPLOT_API FDataPlotOptions
{
	GENERATED_BODY()

	/** A project's write key. It can only send events. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	FString ApiKey;

	/** The address events are sent to. The setup page in DataPlot shows yours. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	FString Host;

	/** Only makes what the project allows stricter. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	EDataPlotPolicy Policy = EDataPlotPolicy::Project;

	/** Ask first here, also if the project does not. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	bool bRequireConsent = false;

	/** Properties with these names are removed, at any depth and however they are capitalized. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	TArray<FString> Blocked;

	/**
	 * Whether to ask DataPlot for the project's policy. Without it only the options here decide, and DataPlot
	 * still removes what the project does not allow.
	 */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	bool bRemotePolicy = true;

	/** Sent with every event. The version of your game is already there. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	FDataPlotProperties Context;

	/** Send as soon as this many events are waiting, at most 500. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	int32 FlushAt = 20;

	/** Send waiting events after this many seconds. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	float FlushInterval = 5.0f;

	/** Most events kept while offline. The oldest are dropped first. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	int32 MaxQueueSize = 1000;

	/** Give up on a request after this many seconds, and retry it. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	int32 Timeout = 10;

	/** Log what the SDK does, as LogDataPlot. */
	UPROPERTY(EditAnywhere, BlueprintReadWrite, Category = "DataPlot")
	bool bDebug = false;
};

DECLARE_DYNAMIC_DELEGATE(FDataPlotCallback);

/**
 * Know what people do in your game, with privacy rules built in.
 *
 *     UDataPlot::Initialize(TEXT("dp_…"), TEXT("https://…"));
 *     UDataPlot::Track(TEXT("level_completed"), FDataPlotProperties().Set(TEXT("level"), 3));
 *
 * Every function returns at once and may be called from any thread.
 */
UCLASS()
class DATAPLOT_API UDataPlot : public UBlueprintFunctionLibrary
{
	GENERATED_BODY()

public:
	/** Starts it. Do it once, such as in `Init` of your game instance. */
	static void Initialize(const FString& ApiKey, const FString& Host);

	/** The same, with more options. Calling it again changes them, except for the policy. */
	UFUNCTION(BlueprintCallable, Category = "DataPlot", meta = (DisplayName = "Initialize DataPlot"))
	static void InitializeWithOptions(const FDataPlotOptions& Options);

	/** Records that something happened. */
	UFUNCTION(BlueprintCallable, Category = "DataPlot", meta = (DisplayName = "Track Event", AutoCreateRefTerm = "Properties"))
	static void Track(const FString& Event, const FDataPlotProperties& Properties);
	static void Track(const FString& Event) { Track(Event, FDataPlotProperties()); }

	/**
	 * Records that something happened, with a name and a description for your team. Without an ID it is made from
	 * the name: `Level completed` becomes `level_completed`.
	 */
	UFUNCTION(BlueprintCallable, Category = "DataPlot", meta = (DisplayName = "Track Named Event", AutoCreateRefTerm = "Properties"))
	static void TrackNamed(const FString& Name, const FString& Id, const FString& Description, const FDataPlotProperties& Properties);

	/** Records that somebody opened a screen, such as a menu or a level. */
	UFUNCTION(BlueprintCallable, Category = "DataPlot", meta = (DisplayName = "Track Screen", AutoCreateRefTerm = "Properties"))
	static void Screen(const FString& Name, const FDataPlotProperties& Properties);
	static void Screen(const FString& Name) { Screen(Name, FDataPlotProperties()); }

	/** Says who the person is, when they sign in. Their earlier anonymous events become theirs. */
	UFUNCTION(BlueprintCallable, Category = "DataPlot", meta = (AutoCreateRefTerm = "Traits"))
	static void Identify(const FString& UserId, const FDataPlotProperties& Traits);
	static void Identify(const FString& UserId) { Identify(UserId, FDataPlotProperties()); }

	/** Puts the person in a group, such as a guild. Later events carry it. */
	UFUNCTION(BlueprintCallable, Category = "DataPlot", meta = (AutoCreateRefTerm = "Traits"))
	static void Group(const FString& GroupId, const FDataPlotProperties& Traits);
	static void Group(const FString& GroupId) { Group(GroupId, FDataPlotProperties()); }

	/** Forgets the person and starts over. Call it when they sign out. */
	UFUNCTION(BlueprintCallable, Category = "DataPlot", meta = (DisplayName = "Reset Person"))
	static void Reset();

	/** Calls back once, on the game thread, if this person has to be asked first. Show your question then. */
	static void OnConsentNeeded(TFunction<void()> Callback);
	UFUNCTION(BlueprintCallable, Category = "DataPlot|Consent", meta = (DisplayName = "On Consent Needed"))
	static void BindConsentNeeded(FDataPlotCallback Callback);

	/** The person said yes: collect from now on, and send what waited for it. Remembered. */
	UFUNCTION(BlueprintCallable, Category = "DataPlot|Consent")
	static void GrantConsent();

	/** The person said no, or changed their mind: stop, and forget who they are. Remembered. */
	UFUNCTION(BlueprintCallable, Category = "DataPlot|Consent")
	static void DenyConsent();

	/** Whether the person has to be asked, and what they answered. On the game thread. */
	UFUNCTION(BlueprintPure, Category = "DataPlot|Consent")
	static EDataPlotConsent GetConsent();

	/** Stops collecting on this device, and drops anything not yet sent. Remembered. */
	UFUNCTION(BlueprintCallable, Category = "DataPlot|Consent")
	static void OptOut();

	/** Collects again after `OptOut`. */
	UFUNCTION(BlueprintCallable, Category = "DataPlot|Consent")
	static void OptIn();

	/** Whether `OptOut` was called on this device. On the game thread. */
	UFUNCTION(BlueprintPure, Category = "DataPlot|Consent")
	static bool HasOptedOut();

	/** Sends every waiting event now, then calls back on the game thread. */
	static void Flush(TFunction<void()> Done);
	UFUNCTION(BlueprintCallable, Category = "DataPlot")
	static void Flush();

	/** Sends what is left and stops, then calls back. Not needed when the game closes. */
	static void Shutdown(TFunction<void()> Done = nullptr);

	UFUNCTION(BlueprintCallable, Category = "DataPlot|Properties", meta = (DisplayName = "Set Text Property"))
	static void SetText(UPARAM(ref) FDataPlotProperties& Properties, const FString& Name, const FString& Value);
	UFUNCTION(BlueprintCallable, Category = "DataPlot|Properties", meta = (DisplayName = "Set Integer Property"))
	static void SetInteger(UPARAM(ref) FDataPlotProperties& Properties, const FString& Name, int32 Value);
	UFUNCTION(BlueprintCallable, Category = "DataPlot|Properties", meta = (DisplayName = "Set Number Property"))
	static void SetNumber(UPARAM(ref) FDataPlotProperties& Properties, const FString& Name, float Value);
	UFUNCTION(BlueprintCallable, Category = "DataPlot|Properties", meta = (DisplayName = "Set Boolean Property"))
	static void SetBoolean(UPARAM(ref) FDataPlotProperties& Properties, const FString& Name, bool Value);
};
