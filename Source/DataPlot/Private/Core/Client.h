#pragma once

#include "Policy.h"

#include <functional>
#include <random>

namespace dataplot
{
	extern const char* const SdkVersion;

	struct Request
	{
		std::string Url;
		std::string ApiKey;
		/** Empty for a `GET`. */
		std::string Body;
		int Timeout = 10;
	};

	struct Response
	{
		/** 0 if there was no answer. */
		int Status = 0;
		std::string Body;
		std::string RetryAfter;
	};

	/** What the core needs from the engine. Everything happens on the game thread. */
	class IHost
	{
	public:
		virtual ~IHost() = default;
		/** Seconds that only go forward, also while the game is paused. */
		virtual double Now() const = 0;
		/** Milliseconds since 1970, in UTC. */
		virtual std::int64_t Clock() const = 0;
		/** A new random UUID. */
		virtual std::string NewId() = 0;
		virtual void Send(const Request& Message, std::function<void(const Response&)> Answer) = 0;
		/** What was written before, or nothing. */
		virtual std::string Read(const std::string& Key) = 0;
		/** Nothing removes it. */
		virtual void Write(const std::string& Key, const std::string& Text) = 0;
		/** What can be known right now, whether or not the policy allows it. */
		virtual Value Facts() = 0;
		virtual void Log(const std::string& Message) = 0;
	};

	enum class Consent { Unknown, NotNeeded, Needed, Granted, Denied };

	struct Options
	{
		std::string ApiKey;
		std::string Address;
		/** Only makes what the project allows stricter. */
		Policy Own = Policy::Everything();
		bool RemotePolicy = true;
		/** Sent with every event. */
		Value Context = Value::Object();
		int FlushAt = 20;
		double FlushInterval = 5;
		int MaxQueueSize = 1000;
		int Timeout = 10;
		bool Debug = false;
	};

	/** An event as things were when it happened. */
	struct Moment
	{
		std::string Name;
		/** From `IHost::Clock`. */
		std::int64_t Time = 0;
		/** An object, or null. */
		Value Properties;
		/** What people see. */
		std::string Title;
		std::string Description;
	};

	/** Holds events and gets them to the ingestion service: batches, retries and pauses. */
	class Sender
	{
	public:
		explicit Sender(IHost& InHost);

		void Configure(const Options& Changes);
		bool IsReady() const { return !ApiKey.empty() && !Address.empty(); }
		/** The key is wrong, so nothing is sent until `Configure` gives another. */
		bool IsRefused() const { return WasRefused; }
		std::size_t MaxQueueSize() const { return MaxSize; }
		void Log(const std::string& Message) const;

		/** From now on unsent events survive a restart. Takes over those of the last run. */
		void Open();
		void Add(const std::string& Name, const std::string& Json);
		/** Forgets everything not yet sent, here and in storage. */
		void Clear();
		/** Writes unsent events now, if they changed: the game may be stopped at any moment. */
		void Save();
		/** To be called every frame. */
		void Tick();
		/** Sends every waiting event now, and calls back when that is done or has failed. */
		void Flush(std::function<void()> Done);
		/** Takes no more time of its own. What is left can still be flushed. */
		void Close() { IsClosed = true; }
		void Ask(const std::string& Path, std::function<void(const Response&)> Answer);
		void Refuse();
		/** How long to wait before the next attempt, in seconds. */
		double Backoff(int Failures);

	private:
		static constexpr double Never = -1;

		void DropOldest();
		void Changed();
		void WakeIn(double Delay);
		void SendNext();
		void Handle(std::size_t Count, const Response& Answer);
		void WaitFor(double Delay);
		void Finish();
		static double RetryAfter(const Response& Answer);

		IHost& Host;
		std::minstd_rand Chance;
		std::string ApiKey;
		std::string Address;
		std::size_t FlushAt = 20;
		double FlushInterval = 5;
		std::size_t MaxSize = 1000;
		int Timeout = 10;
		bool IsDebug = false;

		/** As JSON, in order, without `sent_at`. */
		std::vector<std::string> Queue;
		bool IsKept = false;
		double SaveAt = Never;
		/** When to send next. */
		double Due = Never;
		bool IsRetrying = false;
		bool IsSending = false;
		/** The first ones of the queue, while they are being sent: those that were dropped are not counted. */
		std::size_t InFlight = 0;
		/** Halved when a batch turns out to be too large, until the queue has been sent. */
		std::size_t BatchSize;
		int FailureCount = 0;
		double PausedUntil = Never;
		bool IsClosed = false;
		bool WasRefused = false;
		std::vector<std::function<void()>> WhenDone;
		/** Goes up when the queue is forgotten, so a late answer does not touch the next one. */
		int Generation = 0;
	};

	/**
	 * Policy, consent and identity. It asks for the policy first. Until that is known, and until the person has
	 * agreed if they have to, calls only wait in memory: nothing is read from the device, stored or sent.
	 */
	class Client
	{
	public:
		Client(IHost& InHost, const Options& Settings, std::string InPlatform);

		void Configure(const Options& Settings);
		void OnConsentNeeded(std::function<void()> Callback) { ConsentCallback = std::move(Callback); }
		Consent GetConsent() const;
		bool HasOptedOut() const { return IsOut; }

		void Track(const Moment& What);
		void Identify(const std::string& UserId, const Moment& What);
		void Group(const std::string& GroupId, const Moment& What);
		void Reset();
		void GrantConsent();
		void DenyConsent();
		void OptOut();
		void OptIn();
		void Flush(std::function<void()> Done);
		void Shutdown(std::function<void()> Done);
		/** To be called every frame. */
		void Tick();
		/** Before the game may be stopped. */
		void Save();

	private:
		enum class Choice { None, Granted, Denied };

		void Ask();
		void Asked();
		void Settle(const Policy& Chosen);
		void Advance();
		bool MayNotCollect() const { return IsOut || Answer == Choice::Denied; }
		void Submit(std::function<void()> Call);
		bool Checked(Moment& What) const;
		void Emit(const Moment& What);
		std::string ContinueSession(std::int64_t Time);
		void SaveSession();
		void SaveIdentity();
		void StartOver();
		void Forget();

		IHost& Host;
		Sender Out;
		Policy Own;
		/** What applies here, once it is known. */
		Policy Rules;
		bool IsSettled = false;
		std::string Platform;
		Value Context;
		std::vector<std::function<void()>> Waiting;
		std::vector<std::function<void()>> WhenAsked;
		std::function<void()> ConsentCallback;

		bool IsAsking = false;
		double AskAt = 0;
		int AskFailures = 0;
		Choice Answer = Choice::None;
		bool IsOut = false;
		bool IsConsentNeeded = false;
		bool IsCollecting = false;
		bool IsClosed = false;
		std::string AnonymousId;
		std::string UserId;
		std::string GroupId;
		std::string SessionId;
		std::int64_t SessionLast = 0;
	};

	/** `Level completed!` becomes `level_completed`. */
	std::string ToId(const std::string& Name);
	std::string Timestamp(std::int64_t Milliseconds);
}
