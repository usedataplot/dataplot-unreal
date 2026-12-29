// The core has nothing of Unreal in it, so it is tested without the engine: `sh Tests/run.sh`.
#include "../Source/DataPlot/Private/Core/Client.h"

#include <cstdio>
#include <deque>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <sstream>

using namespace dataplot;

static int Failures = 0;
static int Checks = 0;
static std::string Test;

static void Report(bool IsGood, const std::string& What, int Line)
{
	Checks++;
	if (IsGood) return;
	Failures++;
	std::printf("FAILED line %d, %s: %s\n", Line, Test.c_str(), What.c_str());
}

#define EXPECT(Condition) Report((Condition), #Condition, __LINE__)
#define EXPECT_EQ(Actual, Expected) Same((Actual), (Expected), #Actual, __LINE__)

static std::string Show(const std::string& Any) { return Any; }
static std::string Show(const std::vector<std::string>& Any)
{
	std::string Out;
	for (const std::string& Item : Any) Out += Item + " ";
	return Out;
}
template <typename T> static std::string Show(const T& Any) { return std::to_string(static_cast<long long>(Any)); }

template <typename A, typename B> static void Same(const A& Actual, const B& Expected, const char* What, int Line)
{
	const A Wanted = static_cast<A>(Expected);
	Report(Actual == Wanted, std::string(What) + " is " + Show(Actual) + ", expected " + Show(Wanted), Line);
}

static std::string ReadFile(const std::string& Path)
{
	std::ifstream File(Path);
	std::stringstream Text;
	Text << File.rdbuf();
	return Text.str();
}

static Value Parse(const std::string& Json)
{
	bool IsValid = false;
	Value Result = Value::Read(Json, IsValid);
	Report(IsValid, "valid JSON: " + Json.substr(0, 60), __LINE__);
	return Result;
}

/** A device and an ingestion service that answer right away, and a clock that stands still. */
class World : public IHost
{
public:
	explicit World(std::deque<int> InAnswers = {}) : Answers(std::move(InAnswers)) {}

	std::string PolicyJson = "{}";
	int PolicyStatus = 200;
	std::map<std::string, std::string> Files;
	std::vector<std::vector<Value>> Batches;
	std::vector<std::string> Keys;
	int Asked = 0;
	double Time = 100;
	/** Answers are kept here instead of given, if `IsHolding`. */
	std::deque<std::function<void()>> Held;
	bool IsHolding = false;

	std::vector<Value> Events() const
	{
		std::vector<Value> All;
		for (const std::vector<Value>& Batch : Batches) All.insert(All.end(), Batch.begin(), Batch.end());
		return All;
	}
	std::string Text(std::size_t Index, const char* Name) const
	{
		const std::vector<Value> All = Events();
		const Value* const Found = All.at(Index).Find(Name);
		return Found == nullptr ? "" : Found->Text();
	}
	std::vector<std::string> Names() const
	{
		std::vector<std::string> All;
		for (std::size_t Index = 0; Index < Events().size(); Index++) All.push_back(Text(Index, "event"));
		return All;
	}
	std::string Sizes() const
	{
		std::string All;
		for (const std::vector<Value>& Batch : Batches) All += std::to_string(Batch.size()) + " ";
		return All;
	}

	double Now() const override { return Time; }
	std::int64_t Clock() const override { return 1767323045000; }
	std::string NewId() override
	{
		char Text_[40];
		std::snprintf(Text_, sizeof(Text_), "00000000-0000-4000-8000-%012d", ++Ids);
		return Text_;
	}
	std::string Read(const std::string& Key) override { return Files.count(Key) ? Files[Key] : ""; }
	void Write(const std::string& Key, const std::string& Any) override
	{
		if (Any.empty()) Files.erase(Key);
		else Files[Key] = Any;
	}
	Value Facts() override
	{
		return Parse("{\"os_name\":\"macOS\",\"os_version\":\"27\",\"cpu_cores\":8,\"screen_width\":1512,\"app_version\":\"1.2.0\"}");
	}
	void Log(const std::string&) override {}
	void Send(const Request& Message, std::function<void(const Response&)> Answer) override
	{
		Response Reply;
		if (Message.Url == "http://ingest.test/v1/config")
		{
			Asked++;
			EXPECT(Message.Body.empty());
			Reply.Status = PolicyStatus;
			Reply.Body = "{\"policy\":" + PolicyJson + "}";
		}
		else
		{
			EXPECT_EQ(Message.Url, "http://ingest.test/v1/events");
			Keys.push_back(Message.ApiKey);
			Batches.push_back(Parse(Message.Body).Find("events")->Items());
			Reply.Status = Answers.empty() ? 202 : Answers.front();
			if (!Answers.empty()) Answers.pop_front();
			if (Reply.Status == 429) Reply.RetryAfter = "7";
		}
		if (IsHolding) Held.push_back([Answer, Reply] { Answer(Reply); });
		else Answer(Reply);
	}

private:
	std::deque<int> Answers;
	int Ids = 0;
};

static Options Settings()
{
	Options Result;
	Result.ApiKey = " dp_test ";
	Result.Address = "http://ingest.test/";
	Result.Debug = true;
	return Result;
}

static Moment Of(const std::string& Name, const Value& Properties = Value())
{
	Moment Result;
	Result.Name = Name;
	Result.Time = 1767323045000;
	Result.Properties = Properties;
	return Result;
}

static void Matches(const Value* Actual, const Value& Expected, std::map<std::string, std::string>& Ids, const std::string& Path)
{
	if (Expected.IsObject())
	{
		for (const Value::Field& Member : Expected.Fields())
		{
			Matches(Actual == nullptr ? nullptr : Actual->Find(Member.first), Member.second, Ids, Path + "." + Member.first);
		}
		return;
	}
	if (Expected.Text() == "$absent")
	{
		Report(Actual == nullptr, Path + " should not be there", __LINE__);
		return;
	}
	if (Actual == nullptr)
	{
		Report(false, Path + " is missing", __LINE__);
		return;
	}
	if (Expected.Text().rfind("$anonymous_id", 0) == 0)
	{
		if (!Ids.count(Expected.Text()))
		{
			for (const auto& Known : Ids) Report(Known.second != Actual->Text(), Path + " should be new", __LINE__);
			Ids[Expected.Text()] = Actual->Text();
		}
		Same(Actual->Text(), Ids[Expected.Text()], Path.c_str(), __LINE__);
		return;
	}
	Same(Actual->Write(), Expected.Write(), Path.c_str(), __LINE__);
}

/** What every SDK sends. See the `$comment` in the fixture. */
static void Conformance()
{
	const Value Fixture = Parse(ReadFile("protocol/fixtures/sdk.json"));
	EXPECT(Fixture.Find("scenarios")->Items().size() > 3);
	for (const Value& Scenario : Fixture.Find("scenarios")->Items())
	{
		Test = "conformance: " + Scenario.Find("name")->Text();
		World Device;
		Client Sdk(Device, Settings(), "macos");
		for (const Value& Call : Scenario.Find("calls")->Items())
		{
			// `mutate` changes the caller's object afterwards. Here everything is copied, so there is nothing to change.
			const std::string Method = Call.Find("method")->Text();
			const std::vector<Value>& Args = Call.Find("args")->Items();
			const std::string Id = Args.empty() ? "" : Args[0].Text();
			const Value Properties = Args.size() > 1 ? Args[1] : Value();
			if (Method == "track") Sdk.Track(Of(Id, Properties));
			else if (Method == "identify") Sdk.Identify(Id, Of("", Properties));
			else if (Method == "group") Sdk.Group(Id, Of("", Properties));
			else if (Method == "reset") Sdk.Reset();
			else if (Method == "optOut") Sdk.OptOut();
			else if (Method == "optIn") Sdk.OptIn();
			else Report(false, "unknown method " + Method, __LINE__);
		}
		bool IsDone = false;
		Sdk.Flush([&IsDone] { IsDone = true; });
		EXPECT(IsDone);
		const std::vector<Value>& Expected = Scenario.Find("expect")->Items();
		const std::vector<Value> Actual = Device.Events();
		EXPECT_EQ(Actual.size(), Expected.size());
		std::map<std::string, std::string> Ids;
		std::set<std::string> EventIds;
		for (std::size_t Index = 0; Index < std::min(Actual.size(), Expected.size()); Index++)
		{
			Matches(&Actual[Index], Expected[Index], Ids, std::to_string(Index));
			EventIds.insert(Device.Text(Index, "event_id"));
			EXPECT_EQ(Device.Text(Index, "timestamp"), "2026-01-02T03:04:05.000Z");
			EXPECT_EQ(Device.Text(Index, "sent_at"), "2026-01-02T03:04:05.000Z");
			EXPECT_EQ(Actual[Index].Find("context")->Find("library")->Text(), "dataplot-unreal");
		}
		EXPECT_EQ(EventIds.size(), Expected.size());
	}
}

static void Policies()
{
	const Value Fixture = Parse(ReadFile("protocol/fixtures/policy.json"));
	EXPECT(Fixture.Find("cases")->Items().size() > 5);
	for (const Value& Case : Fixture.Find("cases")->Items())
	{
		Test = "policy: " + Case.Find("name")->Text();
		const std::string Name = Case.Find("preset")->Text();
		const Policy Preset = Name == "eu" ? Policy::Eu() : Name == "balanced" ? Policy::Balanced() : Policy::Everything();
		const Value* const Change = Case.Find("change");
		const Value* const Code = Case.Find("code");
		const Policy Rules = Policy::Read(Change == nullptr ? Value::Object() : *Change, Preset)
			.NarrowedBy(Policy::Read(Code == nullptr ? Value::Object() : *Code, Policy::Everything()));
		Value Context = Value::Object();
		for (const Value::Field& Fact : Case.Find("context")->Fields())
		{
			if (Rules.Allows(Fact.first)) Context.Set(Fact.first, Fact.second);
		}
		EXPECT_EQ(Context.Write(), Case.Find("expect")->Find("context")->Write());
		EXPECT_EQ(Rules.Filter(*Case.Find("properties")).Write(), Case.Find("expect")->Find("properties")->Write());
	}

	Test = "every fact in the policy";
	const std::string Source = ReadFile("protocol/src/policy.ts");
	const std::size_t Start = Source.find("CONTEXT_FIELDS = {");
	const std::string Table = Source.substr(Start, Source.find("} as const", Start) - Start);
	const std::regex Row("(\\w+): \\['(\\w+)'(?:, '(\\w+)')?\\]");
	const char* const Nothing = "{\"ip\":\"none\",\"location\":\"none\",\"page\":\"none\",\"device\":\"none\",\"screen\":false,"
		"\"locale\":false,\"campaign\":false,\"session\":false,\"technical\":false}";
	int Rows = 0;
	for (std::sregex_iterator Found(Table.begin(), Table.end(), Row), End; Found != End; ++Found, ++Rows)
	{
		Value Only = Parse(Nothing);
		Report(!Policy::Read(Only).Allows((*Found)[1]), (*Found)[1].str() + " needs permission", __LINE__);
		Only.Set((*Found)[2], (*Found)[3].matched ? Value((*Found)[3].str()) : Value(true));
		Report(Policy::Read(Only).Allows((*Found)[1]), (*Found)[1].str() + " is allowed by its own setting", __LINE__);
	}
	EXPECT(Rows > 30);
	EXPECT(Policy::Read(Parse("{\"consent\":\"what\",\"device\":7}")).Consent);
	EXPECT(Policy::Read(Parse("{\"device\":7}")).Device == DeviceLevel::None);
}

static void Json()
{
	Test = "json";
	const std::string Same_ = "{\"a\":[1,-2.5,1e+300,true,null,{}],\"b\":\"\\\"\\\\\\u000a\",\"big\":9007199254740993,\"tenth\":0.1}";
	EXPECT_EQ(Parse(Same_).Write(), Same_);
	EXPECT_EQ(Parse("\"\\u00e6\\ud83d\\ude00\\/\"").Text(), "æ😀/");
	EXPECT_EQ(Value(std::strtod("nan", nullptr)).Write(), "null");
	EXPECT_EQ(Value(static_cast<double>(0.1f)).Write(), "0.10000000149011612");
	for (const char* const Bad : {"", "{", "[1,", "{\"a\"}", "\"open", "tru", "1 2", "--1", "\"\\u12\"", "{\"a\":1,}"})
	{
		bool IsValid = true;
		Value::Read(Bad, IsValid);
		Report(!IsValid, std::string("not JSON: ") + Bad, __LINE__);
	}
	EXPECT_EQ(Timestamp(0), "1970-01-01T00:00:00.000Z");
	EXPECT_EQ(Timestamp(951782399999), "2000-02-28T23:59:59.999Z");
	EXPECT_EQ(Timestamp(1709164800000), "2024-02-29T00:00:00.000Z");
	EXPECT_EQ(ToId(" Level completed! "), "level_completed");
	EXPECT_EQ(ToId("Købte 3 æbler"), "købte_3_æbler");
}

static void Asking()
{
	Test = "asks for the policy and only makes it stricter";
	World Device;
	Device.PolicyJson = "{\"device\":\"basic\",\"blocked\":[\"email\"]}";
	Options Strict = Settings();
	Strict.Own.Screen = Strict.Own.Session = false;
	Client Sdk(Device, Strict, "macos");
	Sdk.Track(Of("a", Parse("{\"Email\":\"ada@example.com\",\"plan\":\"pro\"}")));
	Sdk.Flush(nullptr);
	const Value Event = Device.Events().at(0);
	EXPECT_EQ(Event.Find("properties")->Write(), "{\"plan\":\"pro\"}");
	EXPECT_EQ(Event.Find("context")->Write(),
		"{\"os_name\":\"macOS\",\"app_version\":\"1.2.0\",\"library\":\"dataplot-unreal\",\"library_version\":\"0.1.0\",\"platform\":\"macos\"}");
	EXPECT_EQ(Device.Asked, 1);

	Test = "asks again when there was no answer";
	World Offline;
	Offline.PolicyStatus = 500;
	Client Second(Offline, Settings(), "macos");
	Second.Track(Of("a"));
	Second.Tick();
	Second.Tick();
	EXPECT_EQ(Offline.Asked, 1);
	EXPECT(Second.GetConsent() == Consent::Unknown);
	EXPECT(Offline.Files.empty());
	Offline.PolicyStatus = 404;
	Offline.Time += 1;
	Second.Tick();
	EXPECT(Second.GetConsent() == Consent::NotNeeded);
	Offline.Time += 5;
	Second.Tick();
	EXPECT_EQ(Offline.Names(), std::vector<std::string>{"a"});
}

static void Consents()
{
	Test = "keeps and sends nothing before a yes";
	World Device;
	Device.PolicyJson = "{\"consent\":true}";
	int Asked = 0;
	Client Sdk(Device, Settings(), "macos");
	Sdk.OnConsentNeeded([&Asked] { Asked++; });
	Sdk.Track(Of("a"));
	Sdk.Tick();
	Sdk.Tick();
	Sdk.Flush(nullptr);
	EXPECT_EQ(Asked, 1);
	EXPECT(Sdk.GetConsent() == Consent::Needed);
	EXPECT(Device.Files.empty());
	EXPECT(Device.Batches.empty());
	Sdk.GrantConsent();
	Sdk.Flush(nullptr);
	Client Next(Device, Settings(), "macos");
	Next.OnConsentNeeded([&Asked] { Asked++; });
	Next.Track(Of("b"));
	Next.Tick();
	Next.Flush(nullptr);
	EXPECT_EQ(Asked, 1);
	EXPECT_EQ(Device.Names(), (std::vector<std::string>{"a", "b"}));
	EXPECT_EQ(Device.Text(0, "anonymous_id"), Device.Text(1, "anonymous_id"));
	EXPECT_EQ(Device.Events()[0].Find("context")->Find("session_id")->Text(), Device.Events()[1].Find("context")->Find("session_id")->Text());

	Test = "a no forgets everything but the answer";
	Next.Identify("ada", Of(""));
	Next.Save();
	Next.DenyConsent();
	Next.Track(Of("after"));
	Next.Flush(nullptr);
	EXPECT_EQ(Device.Names().size(), 2);
	EXPECT_EQ(Device.Files.size(), 1);
	EXPECT_EQ(Device.Files["consent"], "denied");

	Test = "a no while sending is not undone by the answer";
	World Slow;
	Client Third(Slow, Settings(), "macos");
	Third.Flush(nullptr);
	Third.Track(Of("a"));
	Slow.IsHolding = true;
	Third.Flush(nullptr);
	Third.OptOut();
	EXPECT(Third.HasOptedOut());
	Third.OptIn();
	Third.Track(Of("b"));
	Slow.Held.at(0)();
	Slow.Held.at(1)();
	EXPECT_EQ(Slow.Names(), (std::vector<std::string>{"a", "b"}));
	EXPECT(Slow.Text(0, "anonymous_id") != Slow.Text(1, "anonymous_id"));
}

static void Sending()
{
	Test = "sends by itself";
	{
		World Device;
		Options Few = Settings();
		Few.FlushAt = 2;
		Client Sdk(Device, Few, "macos");
		Sdk.Track(Of("alone"));
		Sdk.Tick();
		EXPECT(Device.Batches.empty());
		Device.Time += 5;
		Sdk.Tick();
		EXPECT_EQ(Device.Sizes(), "1 ");
		Sdk.Track(Of("first"));
		Sdk.Track(Of("second"));
		Sdk.Tick();
		EXPECT_EQ(Device.Sizes(), "1 2 ");
	}
	for (const int Status : {500, 0, 408, 429})
	{
		Test = "retries after " + std::to_string(Status);
		World Device({Status});
		Client Sdk(Device, Settings(), "macos");
		Sdk.Track(Of("a"));
		Sdk.Flush(nullptr);
		Device.Time += Status == 429 ? 6.9 : 0.4;
		Sdk.Tick();
		EXPECT_EQ(Device.Sizes(), "1 ");
		Device.Time += 1;
		Sdk.Tick();
		EXPECT_EQ(Device.Sizes(), "1 1 ");
		EXPECT_EQ(Device.Text(0, "event_id"), Device.Text(1, "event_id"));
	}
	for (const int Status : {413, 401, 402, 400})
	{
		Test = "after " + std::to_string(Status);
		World Device({Status});
		Client Sdk(Device, Settings(), "macos");
		for (int Count = 0; Count < 3; Count++) Sdk.Track(Of("a"));
		Sdk.Flush(nullptr);
		if (Status == 402) Sdk.Track(Of("waits"));
		Sdk.Flush(nullptr);
		EXPECT_EQ(Device.Sizes(), Status == 413 ? "3 2 1 " : "3 ");
		if (Status == 402)
		{
			Device.Time += 300;
			Sdk.Tick();
			EXPECT_EQ(Device.Names().back(), "waits");
		}
		if (Status == 401)
		{
			Options Other = Settings();
			Other.ApiKey = "dp_new";
			Sdk.Configure(Other);
			Sdk.Flush(nullptr);
			EXPECT_EQ(Device.Keys, (std::vector<std::string>{"dp_test", "dp_new"}));
		}
	}
	Test = "unsent events survive a restart";
	{
		World Device({500});
		Options Small = Settings();
		Small.MaxQueueSize = 2;
		Client Sdk(Device, Small, "macos");
		for (const char* const Name : {"a", "b", "c"}) Sdk.Track(Of(Name));
		Sdk.Flush(nullptr);
		Device.Files["queue"] += "\n{\"event_id\":\"half";
		Client Next(Device, Settings(), "macos");
		Next.Flush(nullptr);
		EXPECT_EQ(Device.Names(), (std::vector<std::string>{"b", "c", "b", "c"}));
		EXPECT(!Device.Files.count("queue"));
	}
	Test = "a full queue does not lose what came while sending";
	{
		World Device;
		Options Small = Settings();
		Small.MaxQueueSize = 2;
		Client Sdk(Device, Small, "macos");
		Sdk.Flush(nullptr);
		Sdk.Track(Of("a"));
		Sdk.Track(Of("b"));
		Device.IsHolding = true;
		Sdk.Flush(nullptr);
		Sdk.Track(Of("c"));
		Device.Held.at(0)();
		Device.Held.at(1)();
		EXPECT_EQ(Device.Names(), (std::vector<std::string>{"a", "b", "c"}));
	}
	Test = "leaves out what cannot be sent";
	{
		World Device;
		Client Sdk(Device, Settings(), "macos");
		Sdk.Track(Of("deep", Parse("{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":[1]}}}}}")));
		Sdk.Track(Of("fine", Parse("{\"a\":{\"a\":{\"a\":{\"a\":{\"a\":1}}}}}")));
		Sdk.Track(Of("large", Parse("{\"a\":\"" + std::string(40000, 'x') + "\"}")));
		Sdk.Track(Of(" "));
		Sdk.Track(Of(std::string(201, 'x')));
		Moment Named = Of("");
		Named.Title = " Level completed! ";
		Sdk.Track(Named);
		bool IsDone = false;
		Sdk.Shutdown([&IsDone] { IsDone = true; });
		Sdk.Track(Of("late"));
		Sdk.Flush(nullptr);
		EXPECT(IsDone);
		EXPECT_EQ(Device.Names(), (std::vector<std::string>{"fine", "level_completed"}));
		EXPECT_EQ(Device.Events()[1].Find("context")->Find("event_name")->Text(), "Level completed!");
	}
}

int main()
{
	Json();
	Conformance();
	Policies();
	Asking();
	Consents();
	Sending();
	Test = "version";
	EXPECT_EQ(Parse(ReadFile("../DataPlot.uplugin")).Find("VersionName")->Text(), SdkVersion);
	std::printf("%d checks, %d failed\n", Checks, Failures);
	return Failures == 0 ? 0 : 1;
}
