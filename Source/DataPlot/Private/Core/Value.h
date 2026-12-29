#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace dataplot
{
	/** A piece of JSON. Text is UTF-8. The fields of an object keep their order. */
	class Value
	{
	public:
		enum class Kind { Null, Bool, Integer, Number, Text, List, Object };
		using Field = std::pair<std::string, Value>;

		Value() = default;
		Value(bool Yes) : Type(Kind::Bool), Integer(Yes ? 1 : 0) {}
		Value(int Whole) : Type(Kind::Integer), Integer(Whole) {}
		Value(std::int64_t Whole) : Type(Kind::Integer), Integer(Whole) {}
		/** What is not a number becomes null, as JSON has no word for it. */
		Value(double Any);
		Value(std::string Any) : Type(Kind::Text), String(std::move(Any)) {}
		Value(const char* Any) : Type(Kind::Text), String(Any) {}

		static Value List() { return Value(Kind::List); }
		static Value Object() { return Value(Kind::Object); }

		/** What the text says. `IsValid` becomes false if it is not JSON. */
		static Value Read(const std::string& Json, bool& IsValid);

		Kind Is() const { return Type; }
		bool IsNull() const { return Type == Kind::Null; }
		bool IsObject() const { return Type == Kind::Object; }
		bool IsText() const { return Type == Kind::Text; }
		bool IsTrue() const { return Type == Kind::Bool && Integer != 0; }
		bool IsFalse() const { return Type == Kind::Bool && Integer == 0; }
		std::int64_t Whole() const { return Integer; }
		const std::string& Text() const { return String; }
		const std::vector<Value>& Items() const { return Children; }
		const std::vector<Field>& Fields() const { return Members; }

		/** Null if there is no such field. */
		const Value* Find(const std::string& Name) const;
		void Set(const std::string& Name, Value Child);
		void Add(Value Child) { Children.push_back(std::move(Child)); }

		/** How many objects and lists are inside each other: 1 for a flat object, 0 for a number. */
		int Depth() const;

		std::string Write() const;

	private:
		explicit Value(Kind Any) : Type(Any) {}
		void WriteTo(std::string& Out) const;

		Kind Type = Kind::Null;
		std::int64_t Integer = 0;
		double Real = 0;
		std::string String;
		std::vector<Value> Children;
		std::vector<Field> Members;
	};
}
