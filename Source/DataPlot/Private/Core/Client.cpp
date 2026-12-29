#include "Client.h"

#include <cstdio>

namespace dataplot
{
	namespace
	{
		/** A visit ends after this long without an event. */
		constexpr std::int64_t SessionMs = 30 * 60 * 1000;
		constexpr std::size_t MaxNameLength = 200;
		constexpr std::size_t MaxDescriptionLength = 500;
		constexpr int MaxDepth = 5;

		bool IsContinuation(char Letter) { return (static_cast<unsigned char>(Letter) & 0xC0) == 0x80; }

		/** Without space around it, and at most so many characters. */
		std::string Shortened(const std::string& Any, std::size_t Length)
		{
			const std::size_t First = Any.find_first_not_of(" \t\r\n");
			if (First == std::string::npos) return "";
			const std::string Text = Any.substr(First, Any.find_last_not_of(" \t\r\n") - First + 1);
			std::size_t Count = 0;
			for (std::size_t At = 0; At < Text.size(); At++)
			{
				if (!IsContinuation(Text[At]) && ++Count > Length) return Text.substr(0, At);
			}
			return Text;
		}

		bool IsId(const std::string& Id)
		{
			std::size_t Count = 0;
			for (const char Letter : Id) Count += IsContinuation(Letter) ? 0 : 1;
			return Count <= MaxNameLength && Id.find_first_not_of(" \t\r\n") != std::string::npos;
		}

		std::string TextIn(const Value& Json, const char* Name)
		{
			const Value* const Found = Json.Find(Name);
			return Found == nullptr ? "" : Found->Text();
		}
	}

	std::string ToId(const std::string& Name)
	{
		std::string Id;
		for (const char Letter : Name)
		{
			const bool IsCapital = Letter >= 'A' && Letter <= 'Z';
			// Bytes above ASCII are parts of letters in other languages.
			const bool IsLetter = IsCapital || (Letter >= 'a' && Letter <= 'z') || (Letter >= '0' && Letter <= '9') ||
				static_cast<unsigned char>(Letter) >= 0x80;
			if (IsLetter) Id += IsCapital ? static_cast<char>(Letter + 32) : Letter;
			else if (!Id.empty() && Id.back() != '_') Id += '_';
		}
		if (!Id.empty() && Id.back() == '_') Id.pop_back();
		return Id;
	}

	std::string Timestamp(std::int64_t Milliseconds)
	{
		// The date from the number of days: every 400 years are alike. Counted from 1 March, so a leap day is last.
		const std::int64_t Days = Milliseconds / 86400000 + 719468;
		const std::int64_t Rest = Milliseconds % 86400000;
		const std::int64_t Era = Days / 146097;
		const std::int64_t DayOfEra = Days % 146097;
		const std::int64_t YearOfEra = (DayOfEra - DayOfEra / 1460 + DayOfEra / 36524 - DayOfEra / 146096) / 365;
		const std::int64_t DayOfYear = DayOfEra - (365 * YearOfEra + YearOfEra / 4 - YearOfEra / 100);
		const std::int64_t Shifted = (5 * DayOfYear + 2) / 153;
		const std::int64_t Day = DayOfYear - (153 * Shifted + 2) / 5 + 1;
		const std::int64_t Month = Shifted < 10 ? Shifted + 3 : Shifted - 9;
		const std::int64_t Year = YearOfEra + Era * 400 + (Month <= 2 ? 1 : 0);
		char Text[96];
		std::snprintf(Text, sizeof(Text), "%04d-%02d-%02dT%02d:%02d:%02d.%03dZ", static_cast<int>(Year), static_cast<int>(Month),
			static_cast<int>(Day), static_cast<int>(Rest / 3600000), static_cast<int>(Rest / 60000 % 60),
			static_cast<int>(Rest / 1000 % 60), static_cast<int>(Rest % 1000));
		return Text;
	}

	Client::Client(IHost& InHost, const Options& Settings, std::string InPlatform)
		: Host(InHost), Out(InHost), Own(Settings.Own), Platform(std::move(InPlatform))
	{
		IsOut = Host.Read("opt_out") == "true";
		const std::string Known = Host.Read("consent");
		Answer = Known == "granted" ? Choice::Granted : Known == "denied" ? Choice::Denied : Choice::None;
		Configure(Settings);
		if (!Out.IsReady()) Host.Log("Initialize needs an API key and a host: nothing will be sent");
		if (!Settings.RemotePolicy) Settle(Policy::Balanced());
	}

	void Client::Configure(const Options& Settings)
	{
		Out.Configure(Settings);
		Context = Settings.Context;
		// With the next frame.
		AskAt = 0;
	}

	Consent Client::GetConsent() const
	{
		if (Answer == Choice::Granted) return Consent::Granted;
		if (Answer == Choice::Denied) return Consent::Denied;
		if (!IsSettled) return Consent::Unknown;
		return Rules.Consent ? Consent::Needed : Consent::NotNeeded;
	}

	void Client::Track(const Moment& What)
	{
		Moment Event = What;
		if (Checked(Event)) Submit([this, Event] { Emit(Event); });
	}

	void Client::Identify(const std::string& NewUserId, const Moment& What)
	{
		Moment Event = What;
		Event.Name = "$identify";
		if (!IsId(NewUserId) || !Checked(Event)) return;
		Submit([this, NewUserId, Event]
		{
			// An anonymous ID belongs to one person: a different user on this device starts over.
			if (!UserId.empty() && UserId != NewUserId) StartOver();
			UserId = NewUserId;
			SaveIdentity();
			Emit(Event);
		});
	}

	void Client::Group(const std::string& NewGroupId, const Moment& What)
	{
		Moment Event = What;
		Event.Name = "$group";
		if (!Event.Properties.IsObject()) Event.Properties = Value::Object();
		Event.Properties.Set("group_id", NewGroupId);
		if (!IsId(NewGroupId) || !Checked(Event)) return;
		Submit([this, NewGroupId, Event]
		{
			GroupId = NewGroupId;
			SaveIdentity();
			Emit(Event);
		});
	}

	void Client::Reset()
	{
		Submit([this]
		{
			StartOver();
			SaveIdentity();
			SessionId.clear();
			Host.Write("session", "");
		});
	}

	void Client::GrantConsent()
	{
		Answer = Choice::Granted;
		Host.Write("consent", "granted");
		Advance();
	}

	void Client::DenyConsent()
	{
		Answer = Choice::Denied;
		Forget();
		Host.Write("consent", "denied");
	}

	void Client::OptOut()
	{
		IsOut = true;
		Forget();
		Host.Write("opt_out", "true");
	}

	void Client::OptIn()
	{
		IsOut = false;
		Host.Write("opt_out", "");
		Advance();
	}

	void Client::Flush(std::function<void()> Done)
	{
		if (IsSettled)
		{
			Out.Flush(std::move(Done));
			return;
		}
		WhenAsked.push_back([this, Done] { Out.Flush(Done); });
		Ask();
	}

	void Client::Shutdown(std::function<void()> Done)
	{
		IsClosed = true;
		Flush([this, Done]
		{
			Out.Close();
			if (Done) Done();
		});
	}

	void Client::Tick()
	{
		if (!IsSettled && !IsClosed && AskAt >= 0 && AskAt <= Host.Now()) Ask();
		if (IsConsentNeeded && ConsentCallback && GetConsent() == Consent::Needed)
		{
			const std::function<void()> Callback = std::move(ConsentCallback);
			ConsentCallback = nullptr;
			Callback();
		}
		Out.Tick();
	}

	void Client::Save()
	{
		SaveSession();
		Out.Save();
	}

	/** Asks DataPlot what the project allows, and again later if there is no answer. */
	void Client::Ask()
	{
		if (IsAsking) return;
		AskAt = -1;
		if (!Out.IsReady() || Out.IsRefused())
		{
			Asked();
			return;
		}
		IsAsking = true;
		Out.Ask("/v1/config", [this](const Response& Reply)
		{
			IsAsking = false;
			bool IsValid = false;
			const Value Json = Reply.Status == 200 ? Value::Read(Reply.Body, IsValid) : Value();
			const Value* const Chosen = Json.Find("policy");
			if (Chosen != nullptr && Chosen->IsObject())
			{
				Settle(Policy::Read(*Chosen));
			}
			// An ingestion service from before policies has no such page. Then the default applies.
			else if (Reply.Status == 404) Settle(Policy::Balanced());
			else if (Reply.Status == 401) Out.Refuse();
			else
			{
				const double Delay = Out.Backoff(++AskFailures);
				AskAt = Host.Now() + Delay;
				Out.Log("could not get the data policy (" + std::to_string(Reply.Status) + "), next attempt in " + std::to_string(Delay) + " s");
			}
			Asked();
		});
	}

	void Client::Asked()
	{
		const std::vector<std::function<void()>> Actions = std::move(WhenAsked);
		WhenAsked.clear();
		for (const std::function<void()>& Action : Actions) Action();
	}

	/** The project's policy is known. The stricter of it and the code's own applies. */
	void Client::Settle(const Policy& Chosen)
	{
		Rules = Chosen.NarrowedBy(Own);
		IsSettled = true;
		Advance();
	}

	/** Starts collecting, if everything that has to be settled first is. */
	void Client::Advance()
	{
		if (!IsSettled || IsCollecting) return;
		if (MayNotCollect())
		{
			Waiting.clear();
			return;
		}
		if (Rules.Consent && Answer != Choice::Granted)
		{
			if (!IsConsentNeeded && !ConsentCallback)
			{
				Host.Log("nothing is collected until this person agrees: call GrantConsent or DenyConsent");
			}
			IsConsentNeeded = true;
			return;
		}
		bool IsValid = false;
		const Value Known = Value::Read(Host.Read("identity"), IsValid);
		AnonymousId = TextIn(Known, "anonymous_id");
		UserId = TextIn(Known, "user_id");
		GroupId = TextIn(Known, "group_id");
		if (AnonymousId.empty()) StartOver();
		IsCollecting = true;
		SaveIdentity();
		Out.Open();
		const std::vector<std::function<void()>> Calls = std::move(Waiting);
		Waiting.clear();
		for (const std::function<void()>& Call : Calls) Call();
	}

	/** Does it now if we may, and otherwise keeps it until we know. */
	void Client::Submit(std::function<void()> Call)
	{
		if (MayNotCollect()) return;
		if (IsClosed)
		{
			Out.Log("dropped a call: the client was shut down");
			return;
		}
		if (IsCollecting)
		{
			Call();
			return;
		}
		Waiting.push_back(std::move(Call));
		if (Waiting.size() > Out.MaxQueueSize()) Waiting.erase(Waiting.begin());
	}

	/** Whether the server would take it. Gives it an ID made from its name, if it has none. */
	bool Client::Checked(Moment& What) const
	{
		What.Title = Shortened(What.Title, MaxNameLength);
		What.Description = Shortened(What.Description, MaxDescriptionLength);
		if (What.Name.empty()) What.Name = ToId(What.Title);
		if (!IsId(What.Name))
		{
			Out.Log("an event needs a name of at most " + std::to_string(MaxNameLength) + " characters");
			return false;
		}
		if (What.Properties.Depth() > MaxDepth)
		{
			Out.Log("dropped " + What.Name + ": its properties are nested more than " + std::to_string(MaxDepth) + " deep");
			return false;
		}
		return true;
	}

	void Client::Emit(const Moment& What)
	{
		if (!IsCollecting) return;
		Value About = Value::Object();
		for (const Value& Source : {Host.Facts(), Context})
		{
			for (const Value::Field& Fact : Source.Fields())
			{
				if (!Fact.second.IsNull() && Rules.Allows(Fact.first)) About.Set(Fact.first, Fact.second);
			}
		}
		if (Rules.Session) About.Set("session_id", ContinueSession(What.Time));
		About.Set("library", "dataplot-unreal");
		About.Set("library_version", SdkVersion);
		About.Set("platform", Platform);
		if (!GroupId.empty()) About.Set("group_id", GroupId);
		if (!What.Title.empty()) About.Set("event_name", What.Title);
		if (!What.Description.empty()) About.Set("event_description", What.Description);

		Value Message = Value::Object();
		Message.Set("event_id", Host.NewId());
		Message.Set("event", What.Name);
		Message.Set("anonymous_id", AnonymousId);
		Message.Set("timestamp", Timestamp(What.Time));
		if (!UserId.empty()) Message.Set("user_id", UserId);
		if (What.Properties.IsObject()) Message.Set("properties", Rules.Filter(What.Properties));
		Message.Set("context", About);
		Out.Add(What.Name, Message.Write());
	}

	/** The ID of the visit an event belongs to. */
	std::string Client::ContinueSession(std::int64_t Time)
	{
		if (SessionId.empty())
		{
			bool IsValid = false;
			const Value Kept = Value::Read(Host.Read("session"), IsValid);
			SessionId = TextIn(Kept, "id");
			const Value* const Last = Kept.Find("last");
			SessionLast = Last == nullptr ? 0 : Last->Whole();
		}
		const bool IsNew = SessionId.empty() || Time - SessionLast > SessionMs;
		if (IsNew) SessionId = Host.NewId();
		SessionLast = Time;
		if (IsNew) SaveSession();
		return SessionId;
	}

	void Client::SaveSession()
	{
		if (SessionId.empty()) return;
		Value Kept = Value::Object();
		Kept.Set("id", SessionId);
		Kept.Set("last", SessionLast);
		Host.Write("session", Kept.Write());
	}

	void Client::SaveIdentity()
	{
		Value Known = Value::Object();
		Known.Set("anonymous_id", AnonymousId);
		if (!UserId.empty()) Known.Set("user_id", UserId);
		if (!GroupId.empty()) Known.Set("group_id", GroupId);
		Host.Write("identity", Known.Write());
	}

	void Client::StartOver()
	{
		AnonymousId = Host.NewId();
		UserId.clear();
		GroupId.clear();
	}

	/** Leaves nothing on the device but the choice itself. */
	void Client::Forget()
	{
		Waiting.clear();
		IsCollecting = false;
		AnonymousId.clear();
		UserId.clear();
		GroupId.clear();
		SessionId.clear();
		Out.Clear();
		Host.Write("identity", "");
		Host.Write("session", "");
	}
}
