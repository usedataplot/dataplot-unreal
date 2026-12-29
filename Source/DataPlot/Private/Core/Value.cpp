#include "Value.h"

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace dataplot
{
	namespace
	{
		void WriteText(std::string& Out, const std::string& Any)
		{
			Out += '"';
			for (const char Letter : Any)
			{
				if (Letter == '"' || Letter == '\\')
				{
					Out += '\\';
					Out += Letter;
				}
				else if (static_cast<unsigned char>(Letter) < 0x20)
				{
					char Escaped[8];
					std::snprintf(Escaped, sizeof(Escaped), "\\u%04x", static_cast<unsigned>(static_cast<unsigned char>(Letter)));
					Out += Escaped;
				}
				else
				{
					Out += Letter;
				}
			}
			Out += '"';
		}

		/** The shortest text that reads as the same number. */
		std::string NumberText(double Any)
		{
			char Digits[40];
			for (int Precision = 15; Precision <= 17; Precision++)
			{
				std::snprintf(Digits, sizeof(Digits), "%.*g", Precision, Any);
				if (std::strtod(Digits, nullptr) == Any) break;
			}
			std::string Out = Digits;
			// Some languages write a comma, and a game may have chosen one.
			std::replace(Out.begin(), Out.end(), ',', '.');
			return Out;
		}

		class Reader
		{
		public:
			explicit Reader(const std::string& Any) : Json(Any) {}

			Value ReadAll(bool& IsValid)
			{
				Value Result = ReadValue(0);
				SkipSpace();
				IsValid = !HasFailed && At == Json.size();
				return IsValid ? Result : Value();
			}

		private:
			const std::string& Json;
			std::size_t At = 0;
			bool HasFailed = false;

			char Peek() const { return At < Json.size() ? Json[At] : '\0'; }

			Value Fail()
			{
				HasFailed = true;
				return Value();
			}

			void SkipSpace()
			{
				while (Peek() == ' ' || Peek() == '\n' || Peek() == '\r' || Peek() == '\t') At++;
			}

			bool Take(char Expected)
			{
				SkipSpace();
				if (Peek() != Expected) return false;
				At++;
				return true;
			}

			Value Word(const char* Expected, Value Meaning)
			{
				const std::size_t Length = std::strlen(Expected);
				if (Json.compare(At, Length, Expected) != 0) return Fail();
				At += Length;
				return Meaning;
			}

			Value ReadValue(int Level)
			{
				if (Level > 64) return Fail();
				SkipSpace();
				switch (Peek())
				{
				case '{': return ReadObject(Level);
				case '[': return ReadList(Level);
				case '"': return Value(ReadText());
				case 't': return Word("true", Value(true));
				case 'f': return Word("false", Value(false));
				case 'n': return Word("null", Value());
				default: return ReadNumber();
				}
			}

			Value ReadObject(int Level)
			{
				Value Result = Value::Object();
				At++;
				if (Take('}')) return Result;
				do
				{
					SkipSpace();
					const std::string Name = ReadText();
					if (HasFailed || !Take(':')) return Fail();
					Result.Set(Name, ReadValue(Level + 1));
					if (HasFailed) return Value();
				}
				while (Take(','));
				return Take('}') ? Result : Fail();
			}

			Value ReadList(int Level)
			{
				Value Result = Value::List();
				At++;
				if (Take(']')) return Result;
				do
				{
					Result.Add(ReadValue(Level + 1));
					if (HasFailed) return Value();
				}
				while (Take(','));
				return Take(']') ? Result : Fail();
			}

			Value ReadNumber()
			{
				const std::size_t Start = At;
				while (Peek() != '\0' && std::strchr("+-.0123456789eE", Peek()) != nullptr) At++;
				const std::string Digits = Json.substr(Start, At - Start);
				if (Digits.empty()) return Fail();
				char* End = nullptr;
				if (Digits.find_first_of(".eE") == std::string::npos)
				{
					errno = 0;
					const long long Whole = std::strtoll(Digits.c_str(), &End, 10);
					if (*End == '\0' && errno == 0) return Value(static_cast<std::int64_t>(Whole));
				}
				const double Real = std::strtod(Digits.c_str(), &End);
				return *End == '\0' ? Value(Real) : Fail();
			}

			unsigned ReadHex()
			{
				unsigned Code = 0;
				for (int Digit = 0; Digit < 4; Digit++)
				{
					const char Letter = Peek();
					const char* const Known = "0123456789abcdef";
					const char* const Found = Letter == '\0' ? nullptr : std::strchr(Known, Letter >= 'A' && Letter <= 'F' ? Letter + 32 : Letter);
					if (Found == nullptr)
					{
						HasFailed = true;
						return 0;
					}
					Code = Code * 16 + static_cast<unsigned>(Found - Known);
					At++;
				}
				return Code;
			}

			std::string ReadText()
			{
				std::string Result;
				if (Peek() != '"')
				{
					HasFailed = true;
					return Result;
				}
				At++;
				while (!HasFailed && Peek() != '"')
				{
					if (At >= Json.size())
					{
						HasFailed = true;
						break;
					}
					const char Letter = Json[At++];
					if (Letter != '\\')
					{
						Result += Letter;
						continue;
					}
					const char Escaped = Peek();
					At++;
					switch (Escaped)
					{
					case 'b': Result += '\b'; break;
					case 'f': Result += '\f'; break;
					case 'n': Result += '\n'; break;
					case 'r': Result += '\r'; break;
					case 't': Result += '\t'; break;
					case '"':
					case '\\':
					case '/': Result += Escaped; break;
					case 'u': AddCode(Result, ReadHex()); break;
					default: HasFailed = true;
					}
				}
				At++;
				return Result;
			}

			void AddCode(std::string& Out, unsigned Code)
			{
				if (Code >= 0xD800 && Code < 0xDC00 && Json.compare(At, 2, "\\u") == 0)
				{
					At += 2;
					const unsigned Low = ReadHex();
					Code = Low >= 0xDC00 && Low < 0xE000 ? 0x10000 + ((Code - 0xD800) << 10) + (Low - 0xDC00) : 0xFFFD;
				}
				// Half a character cannot be written as UTF-8.
				if (Code >= 0xD800 && Code < 0xE000) Code = 0xFFFD;
				if (Code < 0x80)
				{
					Out += static_cast<char>(Code);
					return;
				}
				const int More = Code < 0x800 ? 1 : Code < 0x10000 ? 2 : 3;
				const unsigned First = More == 1 ? 0xC0u : More == 2 ? 0xE0u : 0xF0u;
				Out += static_cast<char>(First | (Code >> (6 * More)));
				for (int Rest = More - 1; Rest >= 0; Rest--) Out += static_cast<char>(0x80u | ((Code >> (6 * Rest)) & 0x3Fu));
			}
		};
	}

	Value::Value(double Any)
	{
		if (!std::isfinite(Any)) return;
		Type = Kind::Number;
		Real = Any;
	}

	Value Value::Read(const std::string& Json, bool& IsValid)
	{
		return Reader(Json).ReadAll(IsValid);
	}

	const Value* Value::Find(const std::string& Name) const
	{
		for (const Field& Member : Members)
		{
			if (Member.first == Name) return &Member.second;
		}
		return nullptr;
	}

	void Value::Set(const std::string& Name, Value Child)
	{
		for (Field& Member : Members)
		{
			if (Member.first != Name) continue;
			Member.second = std::move(Child);
			return;
		}
		Members.emplace_back(Name, std::move(Child));
	}

	int Value::Depth() const
	{
		if (Type != Kind::List && Type != Kind::Object) return 0;
		int Deepest = 0;
		for (const Value& Child : Children) Deepest = std::max(Deepest, Child.Depth());
		for (const Field& Member : Members) Deepest = std::max(Deepest, Member.second.Depth());
		return Deepest + 1;
	}

	std::string Value::Write() const
	{
		std::string Out;
		WriteTo(Out);
		return Out;
	}

	void Value::WriteTo(std::string& Out) const
	{
		bool IsFirst = true;
		switch (Type)
		{
		case Kind::Null: Out += "null"; break;
		case Kind::Bool: Out += Integer != 0 ? "true" : "false"; break;
		case Kind::Integer: Out += std::to_string(Integer); break;
		case Kind::Number: Out += NumberText(Real); break;
		case Kind::Text: WriteText(Out, String); break;
		case Kind::List:
			Out += '[';
			for (const Value& Child : Children)
			{
				if (!IsFirst) Out += ',';
				IsFirst = false;
				Child.WriteTo(Out);
			}
			Out += ']';
			break;
		case Kind::Object:
			Out += '{';
			for (const Field& Member : Members)
			{
				if (!IsFirst) Out += ',';
				IsFirst = false;
				WriteText(Out, Member.first);
				Out += ':';
				Member.second.WriteTo(Out);
			}
			Out += '}';
			break;
		}
	}
}
