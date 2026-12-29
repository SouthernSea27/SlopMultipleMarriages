#pragma once

// Native replacements for Papyrus calls whose results we need immediately.
namespace MM::Native
{
	// Papyrus AddToFaction does nothing when the NPC is already a member at any rank
	// (vanilla followers have CurrentFollowerFaction at -1 in their NPC record), so set
	// the rank directly in the reference's faction changes.
	inline void SetFactionRank(RE::Actor* a_actor, RE::TESFaction* a_faction, std::int8_t a_rank)
	{
		if (!a_actor || !a_faction) return;
		auto* xf = a_actor->extraList.GetByType<RE::ExtraFactionChanges>();
		if (!xf) {
			xf = static_cast<RE::ExtraFactionChanges*>(
				RE::BSExtraData::Create(sizeof(RE::ExtraFactionChanges), RE::VTABLE_ExtraFactionChanges[0].address()));
			a_actor->extraList.Add(xf);
		}
		for (auto& fr : xf->factionChanges) {
			if (fr.faction == a_faction) {
				fr.rank = a_rank;
				return;
			}
		}
		RE::FACTION_RANK fr{};
		fr.faction = a_faction;
		fr.rank = a_rank;
		xf->factionChanges.push_back(fr);
	}

	inline void PlayFormSound(RE::FormID a_descriptor)
	{
		auto* desc = RE::TESForm::LookupByID<RE::BGSSoundDescriptorForm>(a_descriptor);
		auto* audio = RE::BSAudioManager::GetSingleton();
		if (!desc || !audio) return;
		RE::BSSoundHandle h;
		if (audio->BuildSoundDataFromDescriptor(h, desc, 0x10)) {
			h.SetVolume(1.0f);
			h.Play();
		}
	}

	inline constexpr RE::FormID kGoldDownSound = 0x0003E955;        // ITMGoldDownSD
	inline constexpr RE::FormID kGoldUpSound = 0x0003E952;          // ITMGoldUpSD
	inline constexpr RE::FormID kGenericUpSound = 0x0003C7BA;       // ITMGenericUpSD
	inline constexpr RE::FormID kIngredientUpSound = 0x0003C7C2;    // ITMGenericIngredientUpSD
	inline constexpr RE::FormID kBowlUpSound = 0x000FC21F;          // ITMIngredientBowlUp
	inline constexpr RE::FormID kPotionUpSound = 0x0003EDBD;        // ITMPotionUpSD
	inline constexpr RE::FormID kClothingUpSound = 0x0003E879;      // ITMClothingUpSD

	inline void PlayPickupSound(RE::TESBoundObject* a_item)
	{
		if (!a_item) return;
		if (auto* ps = a_item->As<RE::BGSPickupPutdownSounds>(); ps && ps->pickupSound) {
			if (auto* audio = RE::BSAudioManager::GetSingleton()) {
				RE::BSSoundHandle h;
				if (audio->BuildSoundDataFromDescriptor(h, ps->pickupSound, 0x10)) {
					h.SetVolume(1.0f);
					h.Play();
					return;
				}
			}
		}
		if (auto* alch = a_item->As<RE::AlchemyItem>()) {
			PlayFormSound(alch->IsFood() ? kIngredientUpSound : kPotionUpSound);
		} else {
			PlayFormSound(kGenericUpSound);
		}
	}

	// Re-evaluate AI shortly after queued Papyrus package overrides have run.
	void EvaluateSoon(RE::FormID a_ref);
}
