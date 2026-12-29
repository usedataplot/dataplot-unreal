#include "Policy.h"

#include <algorithm>
#include <initializer_list>

namespace dataplot
{
	namespace
	{
		template <typename LevelType>
		void ReadLevel(const Value& Json, const char* Name, std::initializer_list<const char*> Names, LevelType& Out)
		{
			const Value* const Found = Json.Find(Name);
			if (Found == nullptr) return;
			Out = LevelType::None;
			int Index = 0;
			for (const char* const Known : Names)
			{
				if (Found->Text() == Known) Out = static_cast<LevelType>(Index);
				Index++;
			}
		}

		void ReadSwitch(const Value& Json, const char* Name, bool& Out)
		{
			if (const Value* const Found = Json.Find(Name)) Out = Found->IsTrue();
		}

		bool IsOneOf(const std::string& Fact, std::initializer_list<const char*> Names)
		{
			return std::any_of(Names.begin(), Names.end(), [&Fact](const char* Name) { return Fact == Name; });
		}

		std::string Lowercase(std::string Any)
		{
			for (char& Letter : Any)
			{
				if (Letter >= 'A' && Letter <= 'Z') Letter = static_cast<char>(Letter + 32);
			}
			return Any;
		}

		Value WithoutNames(const Value& Any, const std::vector<std::string>& Names)
		{
			if (Any.Is() == Value::Kind::List)
			{
				Value Result = Value::List();
				for (const Value& Child : Any.Items()) Result.Add(WithoutNames(Child, Names));
				return Result;
			}
			if (!Any.IsObject()) return Any;
			Value Result = Value::Object();
			for (const Value::Field& Member : Any.Fields())
			{
				if (std::find(Names.begin(), Names.end(), Lowercase(Member.first)) != Names.end()) continue;
				Result.Set(Member.first, WithoutNames(Member.second, Names));
			}
			return Result;
		}
	}

	Policy Policy::Eu()
	{
		Policy Result;
		Result.Consent = true;
		Result.Location = LocationLevel::Country;
		Result.Device = DeviceLevel::Basic;
		return Result;
	}

	Policy Policy::Everything()
	{
		Policy Result;
		Result.Ip = IpLevel::Full;
		Result.Location = LocationLevel::City;
		Result.Page = PageLevel::Full;
		Result.Technical = true;
		return Result;
	}

	Policy Policy::Read(const Value& Json, const Policy& Normal)
	{
		Policy Result = Normal;
		// Asking somebody is the strict answer here.
		if (const Value* const Ask = Json.Find("consent")) Result.Consent = !Ask->IsFalse();
		ReadLevel(Json, "ip", {"none", "shortened", "full"}, Result.Ip);
		ReadLevel(Json, "location", {"none", "country", "region", "city"}, Result.Location);
		ReadLevel(Json, "page", {"none", "path", "full"}, Result.Page);
		ReadLevel(Json, "device", {"none", "basic", "detailed"}, Result.Device);
		ReadSwitch(Json, "screen", Result.Screen);
		ReadSwitch(Json, "locale", Result.Locale);
		ReadSwitch(Json, "campaign", Result.Campaign);
		ReadSwitch(Json, "session", Result.Session);
		ReadSwitch(Json, "technical", Result.Technical);
		if (const Value* const Names = Json.Find("blocked"))
		{
			for (const Value& Name : Names->Items())
			{
				if (Name.IsText()) Result.Blocked.push_back(Name.Text());
			}
		}
		return Result;
	}

	Policy Policy::NarrowedBy(const Policy& Other) const
	{
		Policy Result = *this;
		Result.Consent = Consent || Other.Consent;
		Result.Ip = std::min(Ip, Other.Ip);
		Result.Location = std::min(Location, Other.Location);
		Result.Page = std::min(Page, Other.Page);
		Result.Device = std::min(Device, Other.Device);
		Result.Screen = Screen && Other.Screen;
		Result.Locale = Locale && Other.Locale;
		Result.Campaign = Campaign && Other.Campaign;
		Result.Session = Session && Other.Session;
		Result.Technical = Technical && Other.Technical;
		Result.Blocked.insert(Result.Blocked.end(), Other.Blocked.begin(), Other.Blocked.end());
		return Result;
	}

	bool Policy::Allows(const std::string& Fact) const
	{
		if (Fact == "country") return Location >= LocationLevel::Country;
		if (Fact == "region") return Location >= LocationLevel::Region;
		if (Fact == "city") return Location >= LocationLevel::City;
		if (IsOneOf(Fact, {"device_type", "os_name", "browser_name"})) return Device >= DeviceLevel::Basic;
		if (IsOneOf(Fact, {"os_version", "browser_version", "device_brand", "device_model"})) return Device >= DeviceLevel::Detailed;
		if (IsOneOf(Fact, {"screen_width", "screen_height", "viewport_width", "viewport_height", "pixel_ratio"})) return Screen;
		if (IsOneOf(Fact, {"language", "timezone"})) return Locale;
		if (IsOneOf(Fact, {"page_host", "page_path", "referrer_host"})) return Page >= PageLevel::Path;
		if (IsOneOf(Fact, {"page_url", "page_title", "referrer"})) return Page >= PageLevel::Full;
		if (IsOneOf(Fact, {"utm_source", "utm_medium", "utm_campaign", "utm_term", "utm_content"})) return Campaign;
		if (Fact == "session_id") return Session;
		if (Fact == "ip") return Ip >= IpLevel::Shortened;
		if (IsOneOf(Fact, {"user_agent", "cpu_cores", "memory_gb", "connection_type", "color_scheme", "touch"})) return Technical;
		return true;
	}

	Value Policy::Filter(const Value& Properties) const
	{
		if (Blocked.empty()) return Properties;
		std::vector<std::string> Names;
		for (const std::string& Name : Blocked) Names.push_back(Lowercase(Name));
		return WithoutNames(Properties, Names);
	}
}
