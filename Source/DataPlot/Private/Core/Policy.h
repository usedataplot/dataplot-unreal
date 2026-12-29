#pragma once

#include "Value.h"

namespace dataplot
{
	/** How much of each kind may be known, from least to most. */
	enum class IpLevel { None, Shortened, Full };
	enum class LocationLevel { None, Country, Region, City };
	enum class PageLevel { None, Path, Full };
	enum class DeviceLevel { None, Basic, Detailed };

	/** What may be collected. */
	struct Policy
	{
		bool Consent = false;
		IpLevel Ip = IpLevel::None;
		LocationLevel Location = LocationLevel::Region;
		PageLevel Page = PageLevel::Path;
		DeviceLevel Device = DeviceLevel::Detailed;
		bool Screen = true;
		bool Locale = true;
		bool Campaign = true;
		bool Session = true;
		bool Technical = false;
		std::vector<std::string> Blocked;

		/** What a project has until somebody chooses. */
		static Policy Balanced() { return Policy(); }
		static Policy Eu();
		static Policy Everything();

		/**
		 * Of the project, as the ingestion service sends it. What is missing is as in `Normal`, or balanced, and what makes no
		 * sense is as strict as can be.
		 */
		static Policy Read(const Value& Json, const Policy& Normal);
		static Policy Read(const Value& Json) { return Read(Json, Balanced()); }

		/** The stricter of the two, setting by setting. */
		Policy NarrowedBy(const Policy& Other) const;

		/** Whether a fact may be collected. One we do not know is the game's own, and stays. */
		bool Allows(const std::string& Fact) const;

		/** Without the blocked names, at any depth and however they are capitalized. */
		Value Filter(const Value& Properties) const;
	};
}
