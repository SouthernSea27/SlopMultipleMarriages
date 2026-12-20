#include "Compat.h"
#include "Forms.h"

namespace MM::Compat
{
	namespace
	{
		std::vector<Finding> g_findings;

		std::string Lower(std::string_view a_s)
		{
			std::string s(a_s);
			std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
			return s;
		}

		bool IsBase(std::string_view a_file)
		{
			const auto f = Lower(a_file);
			return f == "skyrim.esm" || f == "update.esm" || f == "dawnguard.esm" || f == "hearthfires.esm" ||
			       f == "dragonborn.esm" || f == "unofficial skyrim special edition patch.esp" || f == "slopmultiplemarriages.esp" ||
			       f.starts_with("cc");
		}

		void Add(std::string a_plugin, std::string a_what, int a_sev)
		{
			auto it = std::ranges::find_if(g_findings, [&](const Finding& x) { return x.plugin == a_plugin && x.what == a_what; });
			if (it == g_findings.end()) g_findings.push_back({ std::move(a_plugin), std::move(a_what), a_sev });
		}

		void CheckOverrides(RE::TESForm* a_form, const char* a_label, int a_sev)
		{
			if (!a_form) return;
			auto* arr = a_form->sourceFiles.array;
			if (!arr) return;
			for (auto* file : *arr) {
				if (!file || IsBase(file->GetFilename())) continue;
				Add(std::string(file->GetFilename()), fmt::format("edits {}", a_label), a_sev);
			}
		}

		void CheckName(std::string_view a_file)
		{
			const auto f = Lower(a_file);
			const bool marriage = f.find("marri") != std::string::npos || f.find("spouse") != std::string::npos;
			const bool mara = f.find("mara") != std::string::npos;
			if (IsBase(a_file)) return;
			if (marriage && (f.find("multi") != std::string::npos || f.find("multiple") != std::string::npos || f.find("poly") != std::string::npos)) {
				Add(std::string(a_file), "looks like another multiple-marriage mod; use only one", 2);
			} else if (marriage) {
				Add(std::string(a_file), "marriage-related plugin", 0);
			} else if (mara) {
				Add(std::string(a_file), "Amulet of Mara / Temple of Mara related plugin (JaySerpa's Amulets of Mara is supported)", 0);
			}
		}
	}

	void Scan()
	{
		g_findings.clear();
		auto& f = Forms::Get();
		CheckOverrides(f.marriage, "the courtship quest (RelationshipMarriage)", 1);
		CheckOverrides(f.wedding, "the wedding quest (RelationshipMarriageWedding)", 1);
		CheckOverrides(f.fin, "the spouse quest (RelationshipMarriageFIN)", 1);
		CheckOverrides(f.breakUp, "the break-up quest", 0);
		CheckOverrides(f.potentialMarriage, "PotentialMarriageFaction", 0);
		CheckOverrides(f.playerMarried, "PlayerMarriedFaction", 0);

		if (auto* dh = RE::TESDataHandler::GetSingleton()) {
			for (auto* file : dh->files) {
				if (file) CheckName(file->GetFilename());
			}
		}
		std::ranges::sort(g_findings, [](const Finding& a, const Finding& b) {
			return a.severity != b.severity ? a.severity > b.severity : a.plugin < b.plugin;
		});
		logger::info("Compatibility scan: {} findings", g_findings.size());
		for (auto& x : g_findings) logger::info("  [{}] {}: {}", x.severity, x.plugin, x.what);
	}

	const std::vector<Finding>& Findings() { return g_findings; }
}
