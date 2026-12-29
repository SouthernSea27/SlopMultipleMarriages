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

	inline bool PlaySoundDescriptor(RE::BGSSoundDescriptorForm* a_desc)
	{
		auto* audio = RE::BSAudioManager::GetSingleton();
		if (!a_desc || !audio) return false;
		RE::BSSoundHandle h;
		if (!audio->BuildSoundDataFromDescriptor(h, a_desc, 0x1A)) {
			logger::warn("Sound: BuildSoundDataFromDescriptor failed for {:08X}", a_desc->GetFormID());
			return false;
		}
		// ITM* descriptors use a 3D mono output model (SOMMono00500_verb, 500-unit radius),
		// so attach to the player's position/3D node instead of leaving the sound at world origin (0,0,0).
		if (auto* player = RE::PlayerCharacter::GetSingleton()) {
			if (auto* node = player->Get3D()) {
				h.SetObjectToFollow(node);
			}
			h.SetPosition(player->GetPosition());
		}
		h.SetVolume(1.0f);
		const bool ok = h.Play();
		if (!ok) {
			logger::warn("Sound: Play() returned false for {:08X}", a_desc->GetFormID());
		}
		return ok;
	}

	inline void PlayFormSound(RE::FormID a_descriptor)
	{
		auto* desc = RE::TESForm::LookupByID<RE::BGSSoundDescriptorForm>(a_descriptor);
		PlaySoundDescriptor(desc);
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
			if (PlaySoundDescriptor(ps->pickupSound)) return;
		}
		// Rings such as Bond of Matrimony have no YNAM pickupSound in Skyrim.esm; use the metallic gold/ring cling.
		if (auto* armo = a_item->As<RE::TESObjectARMO>();
			armo && (armo->HasKeywordString("ArmorJewelry") || armo->HasKeywordString("VendorItemJewelry"))) {
			PlayFormSound(kGoldUpSound);
			return;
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
