#include "Client.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>

namespace dataplot
{
	const char* const SdkVersion = "0.1.0";

	namespace
	{
		// The same numbers as the ingestion service.
		constexpr std::size_t MaxEventBytes = 32 * 1024;
		constexpr std::size_t MaxBodyBytes = 1024 * 1024;
		constexpr std::size_t MaxBatch = 500;
		/** Room for `sent_at` and the comma between events, when estimating a request's size. */
		constexpr std::size_t Overhead = 64;

		// In seconds. The first retry comes after about one, and each one after it waits twice as long.
		constexpr double LongestDelay = 60;
		/** The longest `Retry-After` we honour, so a bad header cannot stop sending for good. */
		constexpr double LongestRetryAfter = 600;
		/** How long to wait after a `402`, unless the server says. */
		constexpr double AllowancePause = 300;
		/** How long unsent events may be in memory only. Writing each one would cost frames. */
		constexpr double SaveAfter = 1;
		const char* const QueueKey = "queue";

		std::string Trimmed(const std::string& Any)
		{
			const std::size_t First = Any.find_first_not_of(" \t\r\n");
			return First == std::string::npos ? "" : Any.substr(First, Any.find_last_not_of(" \t\r\n") - First + 1);
		}
	}

	Sender::Sender(IHost& InHost)
		: Host(InHost), Chance(static_cast<std::minstd_rand::result_type>(InHost.Clock())), BatchSize(MaxBatch)
	{
	}

	void Sender::Configure(const Options& Changes)
	{
		const std::string NewKey = Trimmed(Changes.ApiKey);
		if (!NewKey.empty() && NewKey != ApiKey)
		{
			ApiKey = NewKey;
			WasRefused = false;
		}
		std::string NewAddress = Trimmed(Changes.Address);
		while (!NewAddress.empty() && NewAddress.back() == '/') NewAddress.pop_back();
		if (!NewAddress.empty()) Address = NewAddress;
		FlushAt = std::min(static_cast<std::size_t>(std::max(Changes.FlushAt, 1)), MaxBatch);
		FlushInterval = std::max(Changes.FlushInterval, 0.0);
		MaxSize = static_cast<std::size_t>(std::max(Changes.MaxQueueSize, 1));
		Timeout = std::max(Changes.Timeout, 1);
		IsDebug = Changes.Debug;
		if (!Queue.empty() && Due < 0) WakeIn(FlushInterval);
	}

	void Sender::Log(const std::string& Message) const
	{
		if (IsDebug) Host.Log(Message);
	}

	void Sender::Open()
	{
		IsKept = true;
		const std::string Kept = Host.Read(QueueKey);
		std::vector<std::string> Lines;
		// One on each line. A line that was only half written is of no use.
		for (std::size_t Start = 0; Start < Kept.size();)
		{
			const std::size_t End = std::min(Kept.find('\n', Start), Kept.size());
			const std::string Line = Kept.substr(Start, End - Start);
			bool IsValid = false;
			if (Value::Read(Line, IsValid).Find("event_id") != nullptr && IsValid) Lines.push_back(Line);
			Start = End + 1;
		}
		Queue.insert(Queue.begin(), Lines.begin(), Lines.end());
		DropOldest();
		if (!Queue.empty()) WakeIn(0);
	}

	void Sender::Add(const std::string& Name, const std::string& Json)
	{
		if (Json.size() + Overhead > MaxEventBytes)
		{
			Log("dropped " + Name + ": it is larger than " + std::to_string(MaxEventBytes) + " bytes");
			return;
		}
		Queue.push_back(Json);
		DropOldest();
		Changed();
		Log("queued " + Name);
		if (Queue.size() >= FlushAt && !IsRetrying) WakeIn(0);
		else if (Due < 0) WakeIn(FlushInterval);
	}

	void Sender::DropOldest()
	{
		if (Queue.size() <= MaxSize) return;
		const std::size_t Overflow = Queue.size() - MaxSize;
		Queue.erase(Queue.begin(), Queue.begin() + static_cast<std::ptrdiff_t>(Overflow));
		InFlight -= std::min(InFlight, Overflow);
		Log("dropped the " + std::to_string(Overflow) + " oldest unsent events: the queue is full");
	}

	void Sender::Clear()
	{
		Queue.clear();
		Generation++;
		Host.Write(QueueKey, "");
		IsKept = false;
		SaveAt = Due = Never;
	}

	void Sender::Changed()
	{
		if (SaveAt < 0) SaveAt = Host.Now() + SaveAfter;
	}

	void Sender::Save()
	{
		if (SaveAt < 0 || !IsKept) return;
		SaveAt = Never;
		std::string Text;
		for (const std::string& Json : Queue)
		{
			if (!Text.empty()) Text += '\n';
			Text += Json;
		}
		Host.Write(QueueKey, Text);
	}

	void Sender::Tick()
	{
		if (SaveAt >= 0 && SaveAt <= Host.Now()) Save();
		if (Due >= 0 && Due <= Host.Now()) Flush(nullptr);
	}

	void Sender::Flush(std::function<void()> Done)
	{
		if (Done) WhenDone.push_back(std::move(Done));
		if (IsSending) return;
		Due = Never;
		IsRetrying = false;
		SendNext();
	}

	void Sender::Ask(const std::string& Path, std::function<void(const Response&)> Answer)
	{
		Request Question;
		Question.Url = Address + Path;
		Question.ApiKey = ApiKey;
		Question.Timeout = Timeout;
		Host.Send(Question, std::move(Answer));
	}

	void Sender::Refuse()
	{
		WasRefused = true;
		Host.Log("the API key was refused (401): stopped sending");
	}

	void Sender::WakeIn(double Delay)
	{
		Due = IsClosed ? Never : Host.Now() + Delay;
	}

	void Sender::SendNext()
	{
		const bool IsPaused = Host.Now() < PausedUntil;
		if (Queue.empty() || !IsReady() || WasRefused || IsPaused)
		{
			// Flushing early does not end a pause: wake up when it does.
			if (!Queue.empty() && IsPaused) WaitFor(PausedUntil - Host.Now());
			Finish();
			return;
		}
		// So the server can correct the clock of this device.
		const std::string SentAt = ",\"sent_at\":\"" + Timestamp(Host.Clock()) + "\"}";
		Request Batch;
		Batch.Url = Address + "/v1/events";
		Batch.ApiKey = ApiKey;
		Batch.Timeout = Timeout;
		Batch.Body = "{\"events\":[";
		std::size_t Count = 0;
		for (const std::string& Json : Queue)
		{
			if (Count == BatchSize || (Count > 0 && Batch.Body.size() + Json.size() + Overhead > MaxBodyBytes)) break;
			if (Count > 0) Batch.Body += ',';
			Batch.Body.append(Json, 0, Json.size() - 1);
			Batch.Body += SentAt;
			Count++;
		}
		Batch.Body += "]}";
		IsSending = true;
		InFlight = Count;
		const int Current = Generation;
		Host.Send(Batch, [this, Count, Current](const Response& Answer)
		{
			IsSending = false;
			// Forgotten in the meantime, as somebody said no.
			if (Current != Generation) SendNext();
			else Handle(Count, Answer);
		});
	}

	void Sender::Handle(std::size_t Count, const Response& Answer)
	{
		const int Status = Answer.Status;
		const std::string Events = std::to_string(Count) + " events";
		if (Status == 401)
		{
			Refuse();
		}
		else if (Status == 413 && Count > 1)
		{
			Log("batch too large (413): splitting " + Events + " in two");
			BatchSize = (Count + 1) / 2;
		}
		else if (Status == 0 || Status == 408 || Status == 429 || Status >= 500)
		{
			const double Asked = Status == 429 ? RetryAfter(Answer) : Never;
			const double Delay = Asked >= 0 ? Asked : Backoff(++FailureCount);
			Log((Status == 0 ? std::string("could not reach the server") : "the server answered " + std::to_string(Status)) +
				", next attempt in " + std::to_string(Delay) + " s");
			WaitFor(Delay);
			Finish();
			return;
		}
		else
		{
			// Sent, or a request that cannot be helped by sending it again.
			Queue.erase(Queue.begin(), Queue.begin() + static_cast<std::ptrdiff_t>(InFlight));
			Changed();
			FailureCount = 0;
			if (Status == 402)
			{
				const double Asked = RetryAfter(Answer);
				PausedUntil = Host.Now() + (Asked >= 0 ? Asked : AllowancePause);
				Log("dropped " + Events + ": the allowance is used up (402), pausing");
			}
			else
			{
				// The server may accept a batch and still reject some of its events. It says why.
				Log((Status < 300 ? "sent " : "dropped ") + Events + ": " + std::to_string(Status) + " " + Answer.Body);
			}
		}
		SendNext();
	}

	void Sender::WaitFor(double Delay)
	{
		IsRetrying = true;
		WakeIn(Delay);
	}

	void Sender::Finish()
	{
		BatchSize = MaxBatch;
		Save();
		const std::vector<std::function<void()>> Actions = std::move(WhenDone);
		WhenDone.clear();
		for (const std::function<void()>& Action : Actions) Action();
	}

	double Sender::Backoff(int Failures)
	{
		const double Ceiling = std::min(LongestDelay, std::pow(2.0, std::min(Failures - 1, 10)));
		// Half of it is random, so many devices do not retry at the same moment.
		return Ceiling / 2 + std::uniform_real_distribution<double>(0, Ceiling / 2)(Chance);
	}

	/** What a `Retry-After` header asks for, if it holds seconds. Ours always does. */
	double Sender::RetryAfter(const Response& Answer)
	{
		const std::string& Header = Answer.RetryAfter;
		if (Header.empty() || Header.find_first_not_of("0123456789") != std::string::npos) return Never;
		return std::min(std::strtod(Header.c_str(), nullptr), LongestRetryAfter);
	}
}
