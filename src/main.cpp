// Return to Ashes - burns corpses placed in campfires (uses FEC's fire effect)
#include <RE/Skyrim.h>
#include <SKSE/SKSE.h>
#include <spdlog/sinks/basic_file_sink.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace std::literals;

namespace
{
	constexpr auto INI = "Data/SKSE/Plugins/ReturnToAshes.ini";
	constexpr float TICK = 0.5f;

	struct Config
	{
		float radius = 100.0f;      // horizontal distance to the fire
		float height = 100.0f;      // accepted height difference
		float ignite = 2.0f;        // seconds in the fire before burning
		float ashes = 25.0f;        // seconds in the fire before turning to ash
		float recast = 3.0f;        // interval between fire reapplications
		bool  debug = false;
		std::vector<std::string> models;
		std::string  spellMod = "FEC.esp";
		RE::FormID   spellID = 0x8C7;  // FEC_FireCorpseSpell
	} cfg;

	struct Corpse
	{
		float time = 0.0f;
		float nextCast = 0.0f;
	};

	std::unordered_map<RE::FormID, Corpse> corpses;
	std::unordered_set<RE::FormID>         done;
	std::unordered_set<std::string>        logged;
	RE::SpellItem*                         fireSpell = nullptr;
	std::atomic_bool                       queued = false;
	std::atomic_bool                       inGame = false;

	std::string Lower(std::string s)
	{
		std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
		return s;
	}

	std::string ReadStr(std::string_view key, std::string_view def)
	{
		std::ifstream file(INI);
		for (std::string line; std::getline(file, line);) {
			const auto eq = line.find('=');
			if (eq == std::string::npos || std::string_view(line).substr(0, eq) != key) {
				continue;
			}
			auto value = line.substr(eq + 1);
			value = value.substr(0, value.find(';'));
			while (!value.empty() && (value.back() == ' ' || value.back() == '\t' || value.back() == '\r')) {
				value.pop_back();
			}
			return value;
		}
		return std::string(def);
	}

	float ReadFloat(std::string_view key, float def)
	{
		const auto s = ReadStr(key, "");
		try {
			return s.empty() ? def : std::stof(s);
		} catch (...) {
			return def;
		}
	}

	void LoadConfig()
	{
		cfg.radius = ReadFloat("fRadius", cfg.radius);
		cfg.height = ReadFloat("fHeight", cfg.height);
		cfg.ignite = ReadFloat("fSecondsToBurn", cfg.ignite);
		cfg.ashes = ReadFloat("fSecondsToAsh", cfg.ashes);
		cfg.debug = ReadFloat("bDebug", 0.0f) != 0.0f;
		cfg.spellMod = ReadStr("sSpellPlugin", "FEC.esp");
		try {
			cfg.spellID = std::stoul(ReadStr("sSpellFormID", "0x8C7"), nullptr, 16);
		} catch (...) {}

		auto list = Lower(ReadStr("sFireModels", "fxfirewithembers,campfire01burning,campfireburning,bonfire"));
		cfg.models.clear();
		for (std::size_t start = 0; start <= list.size();) {
			auto end = list.find(',', start);
			if (end == std::string::npos) {
				end = list.size();
			}
			if (end > start) {
				cfg.models.push_back(list.substr(start, end - start));
			}
			start = end + 1;
		}
	}

	bool IsFire(RE::TESObjectREFR& ref)
	{
		const auto base = ref.GetBaseObject();
		if (!base) {
			return false;
		}
		switch (base->GetFormType()) {
		case RE::FormType::Static:
		case RE::FormType::MovableStatic:
		case RE::FormType::Activator:
		case RE::FormType::Hazard:
		case RE::FormType::Light:
		case RE::FormType::Furniture:
			break;
		default:
			return false;
		}
		const auto model = base->As<RE::TESModel>();
		const char* path = model ? model->GetModel() : nullptr;
		if (!path || !*path) {
			return false;
		}
		const auto lower = Lower(path);
		if (cfg.debug && logged.insert(lower).second) {
			spdlog::info("nearby model: {}", lower);
		}
		return std::ranges::any_of(cfg.models, [&](const auto& key) { return lower.find(key) != std::string::npos; });
	}

	// A dead actor's position does not follow a dragged ragdoll, so use the skeleton.
	bool BodyPosition(RE::Actor& actor, RE::NiPoint3& out)
	{
		const auto root = actor.Get3D();
		if (!root) {
			return false;
		}
		for (const auto name : { "NPC Spine2 [Spn2]", "NPC COM [COM ]" }) {
			if (const auto node = root->GetObjectByName(name)) {
				out = node->world.translate;
				return true;
			}
		}
		out = root->worldBound.center;  // creatures
		return true;
	}

	template <class... Args>
	void CallActor(RE::Actor* actor, const char* function, Args... args)
	{
		const auto vm = RE::BSScript::Internal::VirtualMachine::GetSingleton();
		const auto policy = vm ? vm->GetObjectHandlePolicy() : nullptr;
		if (!policy) {
			return;
		}
		const auto handle = policy->GetHandleForObject(RE::Actor::FORMTYPE, actor);
		RE::BSTSmartPointer<RE::BSScript::Object> object;
		if (!vm->FindBoundObject(handle, "Actor", object)) {
			if (!vm->CreateObject("Actor", object) || !object) {
				return;
			}
			vm->GetObjectBindPolicy()->BindObject(object, handle);
		}
		RE::BSTSmartPointer<RE::BSScript::IStackCallbackFunctor> callback;
		auto packed = RE::MakeFunctionArguments(std::move(args)...);
		vm->DispatchMethodCall(object, function, packed, callback);
	}

	void TurnToAsh(RE::Actor* actor)
	{
		const auto id = actor->GetFormID();
		done.insert(id);
		spdlog::info("{:08X} turned to ash", id);

		CallActor(actor, "SetCriticalStage", std::int32_t{ 3 });  // DisintegrateStart
		CallActor(actor, "AttachAshPile", static_cast<RE::TESForm*>(nullptr));  // default ash pile

		const auto handle = actor->GetHandle();
		std::thread([handle]() {
			std::this_thread::sleep_for(1500ms);
			SKSE::GetTaskInterface()->AddTask([handle]() {
				if (const auto ref = handle.get()) {
					CallActor(ref.get(), "SetAlpha", 0.0f, true);
					CallActor(ref.get(), "SetCriticalStage", std::int32_t{ 4 });  // DisintegrateEnd
				}
			});
		}).detach();
	}

	void Update()
	{
		const auto ui = RE::UI::GetSingleton();
		const auto tes = RE::TES::GetSingleton();
		const auto player = RE::PlayerCharacter::GetSingleton();
		if (!inGame || !ui || ui->GameIsPaused() || !tes || !player || !player->Is3DLoaded()) {
			return;
		}

		std::vector<RE::NiPoint3> fires;
		std::vector<RE::Actor*>   dead;
		tes->ForEachReferenceInRange(player, 4096.0f, [&](RE::TESObjectREFR* ref) {
			if (ref && !ref->IsDisabled() && ref->Is3DLoaded()) {
				if (const auto actor = ref->As<RE::Actor>()) {
					if (actor != player && actor->IsDead() && !actor->IsEssential() && !actor->IsSummoned() &&
						!done.contains(actor->GetFormID()) && !actor->extraList.HasType<RE::ExtraAshPileRef>()) {
						dead.push_back(actor);
					}
				} else if (IsFire(*ref)) {
					fires.push_back(ref->GetPosition());
				}
			}
			return RE::BSContainer::ForEachResult::kContinue;
		});

		for (const auto actor : dead) {
			RE::NiPoint3 body;
			if (!BodyPosition(*actor, body)) {
				continue;
			}
			const bool inFire = std::ranges::any_of(fires, [&](const RE::NiPoint3& fire) {
				const float dx = body.x - fire.x;
				const float dy = body.y - fire.y;
				return dx * dx + dy * dy <= cfg.radius * cfg.radius && std::abs(body.z - fire.z) <= cfg.height;
			});
			if (!inFire) {
				continue;  // accumulated time is kept
			}

			auto& state = corpses[actor->GetFormID()];
			state.time += TICK;

			if (state.time >= cfg.ashes) {
				corpses.erase(actor->GetFormID());
				TurnToAsh(actor);
			} else if (state.time >= cfg.ignite && state.time >= state.nextCast && fireSpell) {
				if (const auto caster = actor->GetMagicCaster(RE::MagicSystem::CastingSource::kInstant)) {
					caster->CastSpellImmediate(fireSpell, false, actor, 1.0f, false, 0.0f, nullptr);
					state.nextCast = state.time + cfg.recast;
					spdlog::info("fire applied to {:08X} ({:.1f}s)", actor->GetFormID(), state.time);
				}
			}
		}
	}

	void StartTimer()
	{
		std::thread([]() {
			while (true) {
				std::this_thread::sleep_for(500ms);
				if (inGame && !queued.exchange(true)) {
					SKSE::GetTaskInterface()->AddTask([]() {
						Update();
						queued = false;
					});
				}
			}
		}).detach();
	}

	void OnMessage(SKSE::MessagingInterface::Message* msg)
	{
		switch (msg->type) {
		case SKSE::MessagingInterface::kDataLoaded:
			LoadConfig();
			if (const auto data = RE::TESDataHandler::GetSingleton()) {
				fireSpell = data->LookupForm<RE::SpellItem>(cfg.spellID, cfg.spellMod);
			}
			if (!fireSpell) {
				spdlog::warn("spell {:X} from {} not found: only the ash stage will work", cfg.spellID, cfg.spellMod);
			}
			StartTimer();
			break;
		case SKSE::MessagingInterface::kPreLoadGame:
			inGame = false;
			break;
		case SKSE::MessagingInterface::kPostLoadGame:
		case SKSE::MessagingInterface::kNewGame:
			corpses.clear();
			done.clear();
			inGame = true;
			break;
		default:
			break;
		}
	}

	void SetupLog()
	{
		auto path = SKSE::log::log_directory();
		if (!path) {
			return;
		}
		*path /= "ReturnToAshes.log";
		auto sink = std::make_shared<spdlog::sinks::basic_file_sink_mt>(path->string(), true);
		auto log = std::make_shared<spdlog::logger>("global", std::move(sink));
		log->set_level(spdlog::level::info);
		log->flush_on(spdlog::level::info);
		spdlog::set_default_logger(std::move(log));
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* skse)
{
	SKSE::Init(skse);
	SetupLog();
	SKSE::GetMessagingInterface()->RegisterListener(OnMessage);
	return true;
}
