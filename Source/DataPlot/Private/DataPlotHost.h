#pragma once

#include "Containers/Ticker.h"
#include "Core/Client.h"
#include "CoreMinimal.h"

DECLARE_LOG_CATEGORY_EXTERN(LogDataPlot, Log, All);

/** Gives the core its frames, its requests and its files. Lives until the engine stops. */
class FDataPlotHost final : public dataplot::IHost
{
public:
	explicit FDataPlotHost(const dataplot::Options& Settings);
	virtual ~FDataPlotHost() override;

	dataplot::Client& GetClient() { return *Client; }

	static std::string ToUtf8(const FString& Text);
	static FString FromUtf8(const std::string& Text);

	virtual double Now() const override;
	virtual std::int64_t Clock() const override;
	virtual std::string NewId() override;
	virtual void Send(const dataplot::Request& Message, std::function<void(const dataplot::Response&)> Answer) override;
	virtual std::string Read(const std::string& Key) override;
	virtual void Write(const std::string& Key, const std::string& Text) override;
	virtual dataplot::Value Facts() override;
	virtual void Log(const std::string& Message) override;

private:
	bool Tick(float DeltaTime);
	void Save();
	FString PathOf(const std::string& Key) const;

	TUniquePtr<dataplot::Client> Client;
	/** Gone when this is, so an answer that comes later finds nobody. */
	TSharedPtr<bool> Alive;
	FTSTicker::FDelegateHandle TickHandle;
	FDelegateHandle BackgroundHandle;
	FDelegateHandle ExitHandle;
};
