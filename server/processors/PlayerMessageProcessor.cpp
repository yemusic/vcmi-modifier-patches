/*
 * CGameHandler.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "PlayerMessageProcessor.h"

#include "TurnOrderProcessor.h"

#include "../CGameHandler.h"
#include "../CVCMIServer.h"
#include "../TurnTimerHandler.h"

#include "../../lib/CPlayerState.h"
#include "../../lib/CSkillHandler.h"
#include "../../lib/StartInfo.h"
#include "../../lib/IGameSettings.h"
#include "../../lib/constants/Enumerations.h"
#include "../../lib/entities/artifact/CArtHandler.h"
#include "../../lib/entities/building/CBuilding.h"
#include "../../lib/entities/hero/CHeroHandler.h"
#include "../../lib/entities/ResourceTypeHandler.h"
#include "../../lib/gameState/CGameState.h"
#include "../../lib/mapObjects/CGTownInstance.h"
#include "../../lib/mapObjects/CGHeroInstance.h"
#include "../../lib/mapObjects/MiscObjects.h"
#include "../../lib/modding/IdentifierStorage.h"
#include "../../lib/modding/ModScope.h"
#include "../../lib/mapping/CMap.h"
#include "../../lib/networkPacks/PacksForClient.h"
#include "../../lib/networkPacks/PacksForClientBattle.h"
#include "../../lib/networkPacks/StackLocation.h"
#include "../../lib/networkPacks/BattleChanges.h"
#include "../../lib/battle/BattleInfo.h"
#include "../../lib/battle/Unit.h"
#include "../../lib/battle/CUnitState.h"
#include "../../lib/ResourceSet.h"
#include "../../lib/mapObjects/army/CArmedInstance.h"
#include "../battles/BattleProcessor.h"
#include "../../lib/spells/CSpellHandler.h"
#include "../../lib/json/JsonUtils.h"
#include "../lib/VCMIDirs.h"

PlayerMessageProcessor::PlayerMessageProcessor(CGameHandler * gameHandler)
	: gameHandler(gameHandler)
	, cheatConfig(JsonUtils::assembleFromFiles("config/cheats.json"))
{
}

void PlayerMessageProcessor::playerMessage(PlayerColor player, const std::string & message, ObjectInstanceID currObj)
{
	if(!message.empty() && message[0] == '!')
	{
		broadcastMessage(player, message);
		handleCommand(player, message, currObj);
		return;
	}

	if(handleCheatCode(message, player, currObj))
	{
		if(!gameHandler->gameInfo().getPlayerSettings(player)->isControlledByAI())
		{
			MetaString txt;
			txt.appendLocalString(EMetaText::GENERAL_TXT, 260);
			broadcastSystemMessage(txt);
		}

		if(!player.isSpectator())
			gameHandler->checkVictoryLossConditionsForPlayer(player); //Player enter win code or got required art\creature

		return;
	}

	broadcastMessage(player, message);
}

void PlayerMessageProcessor::commandExit(PlayerColor player, const std::vector<std::string> & words)
{
	bool isHost = gameHandler->gameServer().isPlayerHost(player);
	if(!isHost)
		return;

	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.gameTerminated"));
	gameHandler->gameServer().setState(EServerState::SHUTDOWN);
}

void PlayerMessageProcessor::commandKick(PlayerColor player, const std::vector<std::string> & words)
{
	bool isHost = gameHandler->gameServer().isPlayerHost(player);
	if(!isHost)
		return;

	if(words.size() == 2)
	{
		auto playername = words[1];
		PlayerColor playerToKick(PlayerColor::CANNOT_DETERMINE);
		if(std::all_of(playername.begin(), playername.end(), ::isdigit))
			playerToKick = PlayerColor(std::stoi(playername));
		else
		{
			for (PlayerColor color : PlayerColor::ALL_PLAYERS())
			{
				if(color.toString() == playername)
					playerToKick = color;
			}
		}

		if(playerToKick != PlayerColor::CANNOT_DETERMINE)
		{
			PlayerCheated pc;
			pc.player = playerToKick;
			pc.losingCheatCode = true;
			gameHandler->sendAndApply(pc);
			gameHandler->checkVictoryLossConditionsForPlayer(playerToKick);
		}
	}
}

void PlayerMessageProcessor::commandSave(PlayerColor player, const std::vector<std::string> & words)
{
	bool isHost = gameHandler->gameServer().isPlayerHost(player);
	if(!isHost)
		return;

	if(words.size() == 2)
	{
		gameHandler->save("Saves/" + words[1], PlayerColor::CANNOT_DETERMINE);
		MetaString str;
		str.appendTextID("vcmi.broadcast.gameSavedAs");
		str.appendRawString(" ");
		str.appendRawString(words[1]);
		broadcastSystemMessage(str);
	}
}

void PlayerMessageProcessor::commandCheaters(PlayerColor player, const std::vector<std::string> & words)
{
	int playersCheated = 0;
	for(const auto & playerState : gameHandler->gameState().players)
	{
		if(playerState.second.cheated)
		{
			auto str = MetaString::createFromTextID("vcmi.broadcast.playerCheater");
			str.replaceName(playerState.first);
			broadcastSystemMessage(str);
			playersCheated++;
		}
	}

	if(!playersCheated)
		broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.noCheater"));
}

void PlayerMessageProcessor::commandStatistic(PlayerColor player, const std::vector<std::string> & words)
{
	bool isHost = gameHandler->gameServer().isPlayerHost(player);
	if(!isHost)
		return;

	std::string path = gameHandler->statistics->writeCsv();

	auto str = MetaString::createFromTextID("vcmi.broadcast.statisticFile");
	str.replaceRawString(path);
	broadcastSystemMessage(str);
}

void PlayerMessageProcessor::commandHelp(PlayerColor player, const std::vector<std::string> & words)
{
	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.help.commands"));
	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.help.exit"));
	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.help.kick"));
	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.help.save"));
	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.help.statistic"));
	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.help.commandsAll"));
	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.help.help"));
	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.help.cheaters"));
	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.help.vote"));
}

void PlayerMessageProcessor::commandVote(PlayerColor player, const std::vector<std::string> & words)
{
	if(words.size() < 2)
	{
		broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.vote.allow"));
		broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.vote.force"));
		broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.vote.abort"));
		broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.vote.timer"));
		return;
	}

	if(words[1] == "yes" || words[1] == "no" || words[1] == MetaString::createFromTextID("vcmi.broadcast.vote.yes").toString() || words[1] == MetaString::createFromTextID("vcmi.broadcast.vote.no").toString())
	{
		if(currentVote == ECurrentChatVote::NONE)
		{
			broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.vote.noActive"));
			return;
		}

		if(words[1] == "yes" || words[1] == MetaString::createFromTextID("vcmi.broadcast.vote.yes").toString())
		{
			awaitingPlayers.erase(player);
			if(awaitingPlayers.empty())
				finishVoting();
			return;
		}
		if(words[1] == "no" || words[1] == MetaString::createFromTextID("vcmi.broadcast.vote.no").toString())
		{
			abortVoting();
			return;
		}
	}

	const auto & parseNumber = [](const std::string & input) -> std::optional<int>
	{
		try
		{
			return std::stol(input);
		}
		catch(std::logic_error &)
		{
			return std::nullopt;
		}
	};

	if(words[1] == "simturns" && words.size() > 2)
	{
		if(words[2] == "allow" && words.size() > 3)
		{
			auto daysCount = parseNumber(words[3]);
			if(daysCount && daysCount.value() > 0)
				startVoting(player, ECurrentChatVote::SIMTURNS_ALLOW, daysCount.value());
			return;
		}

		if(words[2] == "force" && words.size() > 3)
		{
			auto daysCount = parseNumber(words[3]);
			if(daysCount && daysCount.value() > 0)
				startVoting(player, ECurrentChatVote::SIMTURNS_FORCE, daysCount.value());
			return;
		}

		if(words[2] == "abort")
		{
			startVoting(player, ECurrentChatVote::SIMTURNS_ABORT, 0);
			return;
		}
	}

	if(words[1] == "timer" && words.size() > 2)
	{
		if(words[2] == "prolong" && words.size() > 3)
		{
			auto secondsCount = parseNumber(words[3]);
			if(secondsCount && secondsCount.value() > 0)
				startVoting(player, ECurrentChatVote::TIMER_PROLONG, secondsCount.value());
			return;
		}
	}

	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.vote.notRecognized"));
}

void PlayerMessageProcessor::finishVoting()
{
	MetaString msg;
	switch(currentVote)
	{
		case ECurrentChatVote::SIMTURNS_ALLOW:
			msg.appendTextID("vcmi.broadcast.vote.success.untilContacts");
			msg.replaceRawString(std::to_string(currentVoteParameter));
			broadcastSystemMessage(msg);
			gameHandler->turnOrder->setMaxSimturnsDuration(currentVoteParameter);
			break;
		case ECurrentChatVote::SIMTURNS_FORCE:
			msg.appendTextID("vcmi.broadcast.vote.success.contactsBlocked");
			msg.replaceRawString(std::to_string(currentVoteParameter));
			broadcastSystemMessage(msg);
			gameHandler->turnOrder->setMinSimturnsDuration(currentVoteParameter);
			break;
		case ECurrentChatVote::SIMTURNS_ABORT:
			msg.appendTextID("vcmi.broadcast.vote.success.nextDay");
			broadcastSystemMessage(msg);
			gameHandler->turnOrder->setMinSimturnsDuration(0);
			gameHandler->turnOrder->setMaxSimturnsDuration(0);
			break;
		case ECurrentChatVote::TIMER_PROLONG:
			msg.appendTextID("vcmi.broadcast.vote.success.timer");
			msg.replaceRawString(std::to_string(currentVoteParameter));
			broadcastSystemMessage(msg);
			gameHandler->turnTimerHandler->prolongTimers(currentVoteParameter * 1000);
			break;
	}

	currentVote = ECurrentChatVote::NONE;
	currentVoteParameter = -1;
}

void PlayerMessageProcessor::abortVoting()
{
	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.vote.aborted"));
	currentVote = ECurrentChatVote::NONE;
}

void PlayerMessageProcessor::startVoting(PlayerColor initiator, ECurrentChatVote what, int parameter)
{
	currentVote = what;
	currentVoteParameter = parameter;

	MetaString msg;
	switch(currentVote)
	{
		case ECurrentChatVote::SIMTURNS_ALLOW:
			msg.appendTextID("vcmi.broadcast.vote.start.untilContacts");
			msg.replaceRawString(std::to_string(parameter));
			broadcastSystemMessage(msg);
			break;
		case ECurrentChatVote::SIMTURNS_FORCE:
			msg.appendTextID("vcmi.broadcast.vote.start.contactsBlocked");
			msg.replaceRawString(std::to_string(parameter));
			broadcastSystemMessage(msg);
			break;
		case ECurrentChatVote::SIMTURNS_ABORT:
			msg.appendTextID("vcmi.broadcast.vote.start.nextDay");
			broadcastSystemMessage(msg);
			break;
		case ECurrentChatVote::TIMER_PROLONG:
			msg.appendTextID("vcmi.broadcast.vote.start.timer");
			msg.replaceRawString(std::to_string(parameter));
			broadcastSystemMessage(msg);
			break;
		default:
			return;
	}

	broadcastSystemMessage(MetaString::createFromTextID("vcmi.broadcast.vote.hint"));
	awaitingPlayers.clear();

	for(PlayerColor player(0); player < PlayerColor::PLAYER_LIMIT; ++player)
	{
		auto state = gameHandler->gameInfo().getPlayerState(player, false);
		if(state && state->isHuman() && initiator != player)
			awaitingPlayers.insert(player);
	}

	if(awaitingPlayers.empty())
		finishVoting();
}

void PlayerMessageProcessor::handleCommand(PlayerColor player, const std::string & message, ObjectInstanceID currObj)
{
	if(message.empty() || message[0] != '!')
		return;

	std::vector<std::string> words;
	boost::split(words, message, boost::is_any_of(" "));

	if(words[0] == "!mod")
	{
		commandMod(player, currObj, words);
		return;
	}

	if(words[0] == "!exit" || words[0] == "!quit")
		commandExit(player, words);
	if(words[0] == "!help")
		commandHelp(player, words);
	if(words[0] == "!vote")
		commandVote(player, words);
	if(words[0] == "!kick")
		commandKick(player, words);
	if(words[0] == "!save")
		commandSave(player, words);
	if(words[0] == "!cheaters")
		commandCheaters(player, words);
	if(words[0] == "!statistic")
		commandStatistic(player, words);
}

void PlayerMessageProcessor::commandMod(PlayerColor player, ObjectInstanceID currObj, const std::vector<std::string> & words)
{
	if(words.size() < 3)
		return;

	if(!gameHandler->gameInfo().getStartInfo()->extraOptionsInfo.cheatsAllowed)
		return;

	const auto toInt = [](const std::string & s) -> int
	{
		try { return std::stoi(s); }
		catch(const std::logic_error &) { return 0; }
	};
	const auto toLong = [](const std::string & s) -> si64
	{
		try { return static_cast<si64>(std::stoll(s)); }
		catch(const std::logic_error &) { return 0; }
	};

	const auto resolvePlayer = [&](const std::string & token) -> PlayerColor
	{
		if(token == "@")
			return player;
		const int value = toInt(token);
		if(value < 0 || value >= PlayerColor::PLAYER_LIMIT)
			return PlayerColor::NEUTRAL;
		return PlayerColor(value);
	};
	const auto resolveHero = [&](const std::string & token) -> const CGHeroInstance *
	{
		if(token == "@")
			return gameHandler->gameInfo().getHero(currObj);
		return gameHandler->gameInfo().getHero(ObjectInstanceID(toInt(token)));
	};

	const std::string & group = words[1];

	if(group == "hero" && words.size() >= 4)
	{
		const CGHeroInstance * hero = resolveHero(words[2]);
		if(!hero)
			return;
		const std::string & action = words[3];

		if(action == "prim" && words.size() >= 6)
		{
			PrimarySkill which = PrimarySkill::ATTACK;
			if(words[4] == "defense") which = PrimarySkill::DEFENSE;
			else if(words[4] == "power" || words[4] == "spellpower") which = PrimarySkill::SPELL_POWER;
			else if(words[4] == "knowledge") which = PrimarySkill::KNOWLEDGE;
			gameHandler->changePrimSkill(hero, which, toLong(words[5]), ChangeValueMode::ABSOLUTE);
		}
		else if(action == "exp" && words.size() >= 5)
		{
			SetHeroExperience pack;
			pack.mode = ChangeValueMode::ABSOLUTE;
			pack.id = hero->id;
			pack.val = toLong(words[4]);
			gameHandler->sendAndApply(pack);
		}
		else if(action == "level" && words.size() >= 5)
		{
			const int level = toInt(words[4]);
			if(level > hero->level)
				gameHandler->giveExperience(hero, LIBRARY->heroh->reqExp(level) - hero->exp);
		}
		else if(action == "skill" && words.size() >= 6)
		{
			const MasteryLevel::Type mastery = static_cast<MasteryLevel::Type>(toInt(words[5]));
			if(words[4] == "all")
			{
				for(const auto & skill : LIBRARY->skillh->objects)
					gameHandler->changeSecSkill(hero, SecondarySkill(skill->getId()), mastery, ChangeValueMode::ABSOLUTE);
			}
			else
				gameHandler->changeSecSkill(hero, SecondarySkill(toInt(words[4])), mastery, ChangeValueMode::ABSOLUTE);
		}
		else if(action == "spells")
			cheatGiveSpells(player, hero);
		else if(action == "morale")
			cheatMaxMorale(player, hero);
		else if(action == "luck")
			cheatMaxLuck(player, hero);
		else if(action == "move" && words.size() >= 5)
			cheatMovement(player, hero, std::vector<std::string>{words[4] == "reset" ? std::string("0") : std::string("1000000")});
		else if(action == "teleport" && words.size() >= 7)
			cheatTeleport(player, hero, std::vector<std::string>{words[4], words[5], words[6]});
		else if(action == "grail")
			cheatGiveGrail(player, hero);
		return;
	}

	if(group == "army" && words.size() >= 7)
	{
		const CGHeroInstance * hero = resolveHero(words[2]);
		if(!hero || words[3] != "slot")
			return;
		const SlotID slot(toInt(words[4]));
		const ObjectInstanceID armyId = hero->id;
		const std::string & creature = words[5];
		const int count = toInt(words[6]);

		if(creature == "none")
		{
			gameHandler->eraseStack(StackLocation(armyId, slot), true);
			return;
		}
		const auto creatureId = LIBRARY->identifiers()->getIdentifierCaseInsensitive(ModScope::scopeGame(), "creature", creature, false);
		if(!creatureId)
			return;
		const CCreature * type = CreatureID(*creatureId).toCreature();
		if(!type)
			return;
		if(hero->hasStackAtSlot(slot))
		{
			gameHandler->changeStackType(StackLocation(armyId, slot), type);
			gameHandler->changeStackCount(StackLocation(armyId, slot), count, ChangeValueMode::ABSOLUTE);
		}
		else
			gameHandler->insertNewStack(StackLocation(armyId, slot), type, count);
		return;
	}

	if(group == "res" && words.size() >= 5)
	{
		const PlayerColor target = resolvePlayer(words[2]);
		GameResID resource;
		if(words[3] == "gold") resource = GameResID::GOLD;
		else if(words[3] == "wood") resource = GameResID::WOOD;
		else if(words[3] == "mercury") resource = GameResID::MERCURY;
		else if(words[3] == "ore") resource = GameResID::ORE;
		else if(words[3] == "sulfur") resource = GameResID::SULFUR;
		else if(words[3] == "crystal") resource = GameResID::CRYSTAL;
		else if(words[3] == "gems") resource = GameResID::GEMS;
		else return;

		ResourceSet resources;
		resources[resource] = toLong(words[4]);
		SetResources pack;
		pack.mode = ChangeValueMode::ABSOLUTE;
		pack.player = target;
		pack.res = resources;
		gameHandler->sendAndApply(pack);
		return;
	}

	if(group == "town" && words.size() >= 4)
	{
		const CGTownInstance * town = gameHandler->gameInfo().getTown(ObjectInstanceID(toInt(words[2])));
		if(town && words[3] == "all")
			cheatBuildTown(player, town);
		return;
	}

	if(group == "map" && words.size() >= 4)
	{
		const PlayerColor target = resolvePlayer(words[2]);
		if(words[3] == "reveal")
			cheatMapReveal(target, true);
		else if(words[3] == "puzzle")
			cheatPuzzleReveal(target);
		return;
	}

	if(group == "battle" && words.size() >= 5)
	{
		const BattleID battleID(toInt(words[2]));
		BattleInfo * battle = nullptr;
		for(auto & current : gameHandler->gs->currentBattles)
		{
			if(current && current->getBattleID() == battleID)
			{
				battle = current.get();
				break;
			}
		}
		if(!battle)
			return;

		const std::string & action = words[3];
		if(action == "win" && words.size() >= 5)
		{
			const int sideValue = toInt(words[4]);
			const BattleSide winner = sideValue == 1 ? BattleSide::DEFENDER : BattleSide::ATTACKER;
			gameHandler->battles->forceWin(battleID, winner);
			return;
		}

		if(action == "set" && words.size() >= 6)
		{
			const uint32_t unitId = static_cast<uint32_t>(toInt(words[4]));
			const battle::Unit * unit = battle->battleGetUnitByID(unitId);
			if(!unit)
				return;
			const int count = toInt(words[5]);
			JsonNode data;
			unit->acquireState()->save(data);
			data["state"]["health"]["fullUnits"].Integer() = count - 1;
			data["state"]["health"]["firstHPleft"].Integer() = unit->acquireState()->getMaxHealth();
			data["state"]["health"]["resurrected"].Integer() = 0;
			BattleUnitsChanged pack;
			pack.battleID = battleID;
			pack.changedStacks.emplace_back(unitId, UnitChanges::EOperation::RESET_STATE);
			pack.changedStacks.back().data = data;
			gameHandler->sendAndApply(pack);
			return;
		}

		if(action == "remove" && words.size() >= 5)
		{
			BattleUnitsChanged pack;
			pack.battleID = battleID;
			pack.changedStacks.emplace_back(static_cast<uint32_t>(toInt(words[4])), UnitChanges::EOperation::REMOVE);
			gameHandler->sendAndApply(pack);
			return;
		}

		if(action == "replace" && words.size() >= 7)
		{
			const battle::Unit * oldUnit = battle->battleGetUnitByID(static_cast<uint32_t>(toInt(words[4])));
			if(!oldUnit)
				return;
			battle::UnitInfo info;
			info.id = battle->battleNextUnitId();
			info.count = toInt(words[6]);
			const auto replacedCreature = LIBRARY->identifiers()->getIdentifierCaseInsensitive(ModScope::scopeGame(), "creature", words[5], false);
			if(!replacedCreature)
				return;
			info.type = CreatureID(*replacedCreature);
			info.side = oldUnit->unitSide();
			info.position = oldUnit->getPosition();
			info.summoned = false;

			BattleUnitsChanged removePack;
			removePack.battleID = battleID;
			removePack.changedStacks.emplace_back(oldUnit->unitId(), UnitChanges::EOperation::REMOVE);
			gameHandler->sendAndApply(removePack);

			JsonNode data;
			info.save(data);
			BattleUnitsChanged addPack;
			addPack.battleID = battleID;
			addPack.changedStacks.emplace_back(info.id, UnitChanges::EOperation::ADD);
			addPack.changedStacks.back().data = data;
			gameHandler->sendAndApply(addPack);
			return;
		}

		if(action == "add" && words.size() >= 8)
		{
			battle::UnitInfo info;
			info.id = battle->battleNextUnitId();
			info.side = toInt(words[4]) == 1 ? BattleSide::DEFENDER : BattleSide::ATTACKER;
			info.count = toInt(words[6]);
			const auto addedCreature = LIBRARY->identifiers()->getIdentifierCaseInsensitive(ModScope::scopeGame(), "creature", words[5], false);
			if(!addedCreature)
				return;
			info.type = CreatureID(*addedCreature);
			info.position = BattleHex(static_cast<si16>(toInt(words[7])));
			info.summoned = false;

			JsonNode data;
			info.save(data);
			BattleUnitsChanged pack;
			pack.battleID = battleID;
			pack.changedStacks.emplace_back(info.id, UnitChanges::EOperation::ADD);
			pack.changedStacks.back().data = data;
			gameHandler->sendAndApply(pack);
			return;
		}
	}
}

void PlayerMessageProcessor::cheatGiveSpells(PlayerColor player, const CGHeroInstance * hero)
{
	if (!hero)
		return;

	///Give hero spellbook
	if (!hero->hasSpellbook())
		gameHandler->giveHeroNewArtifact(hero, ArtifactID::SPELLBOOK, ArtifactPosition::SPELLBOOK);

	///Give all spells with bonus (to allow banned spells)
	GiveBonus giveBonus(GiveBonus::ETarget::OBJECT);
	giveBonus.id = hero->id;
	giveBonus.bonus = Bonus(BonusDuration::PERMANENT, BonusType::SPELLS_OF_LEVEL, BonusSource::OTHER, 0, BonusSourceID());
	//start with level 0 to skip abilities
	for (int level = 1; level <= GameConstants::SPELL_LEVELS; level++)
	{
		giveBonus.bonus.subtype = BonusCustomSubtype::spellLevel(level);
		gameHandler->sendAndApply(giveBonus);
	}

	giveBonus.bonus = Bonus(BonusDuration::PERMANENT, BonusType::HERO_SPELL_CASTS_PER_COMBAT_TURN, BonusSource::OTHER, 99, BonusSourceID());
	gameHandler->sendAndApply(giveBonus);

	///Give mana
	SetMana sm;
	sm.hid = hero->id;
	sm.val = 999;
	sm.mode = ChangeValueMode::ABSOLUTE;
	gameHandler->sendAndApply(sm);
}

void PlayerMessageProcessor::cheatBuildTown(PlayerColor player, const CGTownInstance * town)
{
	if (!town)
		return;

	for (auto & build : town->getTown()->buildings)
	{
		if (town->hasBuilt(build.first))
			continue;

		if (build.second->getNameTranslated().empty())
			continue;

		if (build.first == BuildingID::SHIP)
			continue;

		if (build.first == BuildingID::GRAIL && LIBRARY->engineSettings()->getBoolean(EGameSettings::CHEATS_BUILD_WITHOUT_GRAIL))
			continue;
		
		gameHandler->buildStructure(town->id, build.first, true);
	}
}

void PlayerMessageProcessor::cheatGiveArmy(PlayerColor player, const CGHeroInstance * hero, std::vector<std::string> words)
{
	if (!hero)
		return;

	std::string creatureIdentifier = words.empty() ? "archangel" : words[0];
	std::optional<int> amountPerSlot;

	try
	{
		amountPerSlot = std::stol(words.at(1));
	}
	catch(std::logic_error&)
	{
	}

	std::optional<int32_t> creatureId = LIBRARY->identifiers()->getIdentifierCaseInsensitive(ModScope::scopeGame(), "creature", creatureIdentifier, false);

	if(creatureId.has_value())
	{
		const auto * creature = CreatureID(creatureId.value()).toCreature();

		for (int i = 0; i < GameConstants::ARMY_SIZE; i++)
		{
			if (!hero->hasStackAtSlot(SlotID(i)))
			{
				if (amountPerSlot.has_value())
					gameHandler->insertNewStack(StackLocation(hero->id, SlotID(i)), creature, *amountPerSlot);
				else
					gameHandler->insertNewStack(StackLocation(hero->id, SlotID(i)), creature, 5 * std::pow(10, i));
			}
		}
	}
}

void PlayerMessageProcessor::cheatGiveMachines(PlayerColor player, const CGHeroInstance * hero)
{
	if (!hero)
		return;

	if (!hero->getArt(ArtifactPosition::MACH1))
		gameHandler->giveHeroNewArtifact(hero, ArtifactID::BALLISTA, ArtifactPosition::MACH1);
	if (!hero->getArt(ArtifactPosition::MACH2))
		gameHandler->giveHeroNewArtifact(hero, ArtifactID::AMMO_CART, ArtifactPosition::MACH2);
	if (!hero->getArt(ArtifactPosition::MACH3))
		gameHandler->giveHeroNewArtifact(hero, ArtifactID::FIRST_AID_TENT, ArtifactPosition::MACH3);
}

void PlayerMessageProcessor::cheatGiveArtifacts(PlayerColor player, const CGHeroInstance * hero, std::vector<std::string> words)
{
	if (!hero)
		return;

	if (!words.empty())
	{
		for (auto const & word : words)
		{
			auto artID = LIBRARY->identifiers()->getIdentifierCaseInsensitive(ModScope::scopeGame(), "artifact", word, false);
			if(artID &&  LIBRARY->arth->objects[*artID])
				gameHandler->giveHeroNewArtifact(hero, ArtifactID(*artID), ArtifactPosition::FIRST_AVAILABLE);
		}
	}
	else
	{
		for(int g = 3; g < LIBRARY->arth->objects.size(); ++g)
		{
			if(LIBRARY->arth->objects[g]->canBePutAt(hero) && !LIBRARY->arth->objects[g]->getWarMachine().hasValue())
				gameHandler->giveHeroNewArtifact(hero, ArtifactID(g), ArtifactPosition::FIRST_AVAILABLE);
		}
	}
}

void PlayerMessageProcessor::cheatGiveScrolls(PlayerColor player, const CGHeroInstance * hero)
{
	if(!hero)
		return;

	for(const auto & spell : LIBRARY->spellh->objects)
		if(gameHandler->gameState().isAllowed(spell->getId()) && !spell->isSpecial())
		{
			gameHandler->giveHeroNewScroll(hero, spell->getId(), ArtifactPosition::FIRST_AVAILABLE);
		}
}

void PlayerMessageProcessor::cheatColorSchemeChange(PlayerColor player, ColorScheme scheme)
{
	PlayerCheated pc;
	pc.player = player;
	pc.colorScheme = scheme;
	pc.localOnlyCheat = true;
	gameHandler->sendAndApply(pc);
}

void PlayerMessageProcessor::cheatLevelup(PlayerColor player, const CGHeroInstance * hero, std::vector<std::string> words)
{
	if (!hero)
		return;

	int levelsToGain;
	try
	{
		levelsToGain = std::stol(words.at(0));
	}
	catch(std::logic_error&)
	{
		levelsToGain = 1;
	}

	gameHandler->giveExperience(hero, LIBRARY->heroh->reqExp(hero->level + levelsToGain) - LIBRARY->heroh->reqExp(hero->level));
}

void PlayerMessageProcessor::cheatExperience(PlayerColor player, const CGHeroInstance * hero, std::vector<std::string> words)
{
	if (!hero)
		return;

	int expAmountProcessed;

	try
	{
		expAmountProcessed = std::stol(words.at(0));
	}
	catch(std::logic_error&)
	{
		expAmountProcessed = 10000;
	}

	gameHandler->giveExperience(hero, expAmountProcessed);
}

void PlayerMessageProcessor::cheatMovement(PlayerColor player, const CGHeroInstance * hero, std::vector<std::string> words)
{
	if (!hero)
		return;

	SetMovePoints smp;
	smp.hid = hero->id;
	bool unlimited = false;
	try
	{
		smp.val = std::stol(words.at(0));
	}
	catch(std::logic_error&)
	{
		smp.val = 1000000;
		unlimited = true;
	}

	gameHandler->sendAndApply(smp);

	GiveBonus gb(GiveBonus::ETarget::OBJECT);
	gb.bonus.type = BonusType::FREE_SHIP_BOARDING;
	gb.bonus.duration = unlimited ? BonusDuration::PERMANENT : BonusDuration::ONE_DAY;
	gb.bonus.source = BonusSource::OTHER;
	gb.id = hero->id;
	gameHandler->giveHeroBonus(&gb);

	if(unlimited)
	{
		GiveBonus gb(GiveBonus::ETarget::OBJECT);
		gb.bonus.type = BonusType::UNLIMITED_MOVEMENT;
		gb.bonus.duration = BonusDuration::PERMANENT;
		gb.bonus.source = BonusSource::OTHER;
		gb.id = hero->id;
		gameHandler->giveHeroBonus(&gb);
	}
}

void PlayerMessageProcessor::cheatResources(PlayerColor player, std::vector<std::string> words)
{
	int baseResourceAmount;
	try
	{
		baseResourceAmount = std::stol(words.at(0));
	}
	catch(std::logic_error&)
	{
		baseResourceAmount = 100;
	}

	TResources resources;
	for (auto & i : LIBRARY->resourceTypeHandler->getAllObjects())
		resources[i] = baseResourceAmount;
	resources[EGameResID::GOLD] = baseResourceAmount * 1000;

	gameHandler->giveResources(player, resources);
}

void PlayerMessageProcessor::cheatVictory(PlayerColor player)
{
	PlayerCheated pc;
	pc.player = player;
	pc.winningCheatCode = true;
	gameHandler->sendAndApply(pc);
}

void PlayerMessageProcessor::cheatDefeat(PlayerColor player)
{
	PlayerCheated pc;
	pc.player = player;
	pc.losingCheatCode = true;
	gameHandler->sendAndApply(pc);
}

void PlayerMessageProcessor::cheatMapReveal(PlayerColor player, bool reveal)
{
	FoWChange fc;
	fc.mode = reveal ? ETileVisibility::REVEALED : ETileVisibility::HIDDEN;
	fc.player = player;
	const auto & fowMap = gameHandler->gameState().getPlayerTeam(player)->fogOfWarMap;
	const auto & mapSize = gameHandler->gameState().getMapSize();
	auto hlp_tab = new int3[mapSize.x * mapSize.y * mapSize.z];
	int lastUnc = 0;

	for(int z = 0; z < mapSize.z; z++)
		for(int x = 0; x < mapSize.x; x++)
			for(int y = 0; y < mapSize.y; y++)
				if(!fowMap[int3(x, y, z)] || fc.mode == ETileVisibility::HIDDEN)
					hlp_tab[lastUnc++] = int3(x, y, z);

	fc.tiles.insert(hlp_tab, hlp_tab + lastUnc);
	delete [] hlp_tab;

	if (!fc.tiles.empty())
		gameHandler->sendAndApply(fc);
}

void PlayerMessageProcessor::cheatPuzzleReveal(PlayerColor player)
{
	const TeamState * t = gameHandler->gameState().getPlayerTeam(player);

	for(auto & obj : gameHandler->gameState().getMap().getObjects<CGObelisk>())
	{
		if(!obj->wasVisited(player))
		{
			gameHandler->setObjPropertyID(obj->id, ObjProperty::OBELISK_VISITED, t->id);
			for(const auto & color : t->players)
			{
				gameHandler->setObjPropertyID(obj->id, ObjProperty::VISITED, color);

				PlayerCheated pc;
				pc.player = color;
				gameHandler->sendAndApply(pc);
			}
		}
	}
}

void PlayerMessageProcessor::cheatMaxLuck(PlayerColor player, const CGHeroInstance * hero)
{
	if (!hero)
		return;

	GiveBonus gb;
	gb.bonus = Bonus(BonusDuration::PERMANENT, BonusType::MAX_LUCK, BonusSource::OTHER, 0, BonusSourceID(Obj(Obj::NO_OBJ)));
	gb.id = hero->id;

	gameHandler->giveHeroBonus(&gb);
}

void PlayerMessageProcessor::cheatFly(PlayerColor player, const CGHeroInstance * hero)
{
	if (!hero)
		return;
		
	GiveBonus gb;
	gb.bonus = Bonus(BonusDuration::PERMANENT, BonusType::FLYING_MOVEMENT, BonusSource::OTHER, 0, BonusSourceID(Obj(Obj::NO_OBJ)));
	gb.id = hero->id;

	gameHandler->giveHeroBonus(&gb);
}

void PlayerMessageProcessor::cheatMaxMorale(PlayerColor player, const CGHeroInstance * hero)
{
	if (!hero)
		return;
		
	GiveBonus gb;
	gb.bonus = Bonus(BonusDuration::PERMANENT, BonusType::MAX_MORALE, BonusSource::OTHER, 0, BonusSourceID(Obj(Obj::NO_OBJ)));
	gb.id = hero->id;

	gameHandler->giveHeroBonus(&gb);
}

void PlayerMessageProcessor::cheatSkill(PlayerColor player, const CGHeroInstance * hero, std::vector<std::string> words)
{
	if (!hero)
		return;

	std::string identifier;
	try
	{
		identifier = words.at(0);
	}
	catch(std::logic_error&)
	{
		return;
	}

	MasteryLevel::Type mastery;
	try
	{
		mastery = static_cast<MasteryLevel::Type>(std::stoi(words.at(1)));
	}
	catch(std::logic_error&)
	{
		mastery = MasteryLevel::Type::EXPERT;
	}

	if(identifier == "every")
	{
		for(const auto & skill : LIBRARY->skillh->objects)
			gameHandler->changeSecSkill(hero, SecondarySkill(skill->getId()), mastery, ChangeValueMode::ABSOLUTE);
		return;
	}

	std::optional<int32_t> skillId = LIBRARY->identifiers()->getIdentifierCaseInsensitive(ModScope::scopeGame(), "skill", identifier, false);
	if(!skillId.has_value())
		return;
	
	auto skill = SecondarySkill(skillId.value());
	gameHandler->changeSecSkill(hero, skill, mastery, ChangeValueMode::ABSOLUTE);
}

void PlayerMessageProcessor::cheatTeleport(PlayerColor player, const CGHeroInstance * hero, std::vector<std::string> words)
{
	if (!hero)
		return;

	int3 pos;
	try
	{
		pos.x = std::stoi(words.at(0));
		pos.y = std::stoi(words.at(1));
		pos.z = words.size() > 2 ? std::stoi(words.at(2)) : hero->pos.z;
	}
	catch(std::logic_error&)
	{
		return;
	}

	if(!gameHandler->gameState().getMap().isInTheMap(pos))
		return;

	auto destTile = gameHandler->gameState().getMap().getTile(pos);
	auto heroTile = gameHandler->gameState().getMap().getTile(hero->pos);
	if(!destTile.isClear(&heroTile))
		return;

	gameHandler->moveHero(hero->id, pos, EMovementMode::DIMENSION_DOOR);
}

void PlayerMessageProcessor::cheatGiveGrail(PlayerColor player, const CGHeroInstance * hero)
{
	if (!hero)
		return;

	auto grail = ArtifactID(ArtifactID::GRAIL);
	if(grail.toArtifact()->canBePutAt(hero))
		gameHandler->giveHeroNewArtifact(hero, grail, ArtifactPosition::FIRST_AVAILABLE);
}

bool PlayerMessageProcessor::handleCheatCode(const std::string & cheat, PlayerColor player, ObjectInstanceID currObj)
{
	std::vector<std::string> words;
	boost::split(words, boost::trim_copy(cheat), boost::is_any_of("\t\r\n "));

	if (words.empty() || !gameHandler->gameInfo().getStartInfo()->extraOptionsInfo.cheatsAllowed)
		return false;

	//Make cheat name case-insensitive, but keep words/parameters (e.g. creature name) as it
	std::string cheatName = boost::to_lower_copy(words[0]);
	words.erase(words.begin());

	auto getCheats = [this](const std::string& category)
	{
		std::vector<std::string> tmpCheats;
		for (auto& item : cheatConfig[category].Struct())
		{
			const auto& vec = item.second.Vector();
			std::transform(vec.begin(), vec.end(), std::back_inserter(tmpCheats), [](const auto& v){ return boost::to_lower_copy(v.String()); });
		}
		return tmpCheats;
	};

	auto localCheats = getCheats("localCheats");
	auto townTargetedCheats = getCheats("townTargetedCheats");
	auto playerTargetedCheats = getCheats("playerTargetedCheats");
	auto heroTargetedCheats = getCheats("heroTargetedCheats");

	if(vstd::contains(localCheats, cheatName))
	{
		executeCheatCode(cheatName, player, currObj, words);
		return true;
	}

	if (!vstd::contains(townTargetedCheats, cheatName) && !vstd::contains(playerTargetedCheats, cheatName) && !vstd::contains(heroTargetedCheats, cheatName))
		return false;

	bool playerTargetedCheat = false;

	for (const auto & i : gameHandler->gameState().players)
	{
		if (words.empty())
			break;

		if (i.first == PlayerColor::NEUTRAL)
			continue;

		if (words.front() == "ai" && i.second.human)
			continue;

		if (words.front() != "all" && words.front() != i.first.toString())
			continue;

		std::vector<std::string> parameters = words;

		PlayerCheated pc;
		pc.player = i.first;
		gameHandler->sendAndApply(pc);

		playerTargetedCheat = true;
		parameters.erase(parameters.begin());

		if (vstd::contains(playerTargetedCheats, cheatName))
			executeCheatCode(cheatName, i.first, ObjectInstanceID::NONE, parameters);

		if (vstd::contains(townTargetedCheats, cheatName))
			for (const auto & t : i.second.getTowns())
				executeCheatCode(cheatName, i.first, t->id, parameters);

		if (vstd::contains(heroTargetedCheats, cheatName))
			for (const auto & h : i.second.getHeroes())
				executeCheatCode(cheatName, i.first, h->id, parameters);
	}

	PlayerCheated pc;
	pc.player = player;
	gameHandler->sendAndApply(pc);
	
	if (!playerTargetedCheat)
		executeCheatCode(cheatName, player, currObj, words);
	
	return true;
}

void PlayerMessageProcessor::executeCheatCode(const std::string & cheatName, PlayerColor player, ObjectInstanceID currObj, const std::vector<std::string> & words)
{
	const CGHeroInstance * hero = gameHandler->gameInfo().getHero(currObj);
	const CGTownInstance * town = gameHandler->gameInfo().getTown(currObj);
	if (!town && hero)
		town = hero->getVisitedTown();

	const auto & doCheatGiveSpells = [&]() { cheatGiveSpells(player, hero); };
	const auto & doCheatBuildTown = [&]() { cheatBuildTown(player, town); };
	const auto & doCheatGiveArmyCustom = [&]() { cheatGiveArmy(player, hero, words); };
	const auto & doCheatGiveArmyFixed = [&](std::vector<std::string> customWords) { cheatGiveArmy(player, hero, customWords); };
	const auto & doCheatGiveMachines = [&]() { cheatGiveMachines(player, hero); };
	const auto & doCheatGiveArtifacts = [&]() { cheatGiveArtifacts(player, hero, words); };
	const auto & doCheatLevelup = [&]() { cheatLevelup(player, hero, words); };
	const auto & doCheatExperience = [&]() { cheatExperience(player, hero, words); };
	const auto & doCheatMovement = [&]() { cheatMovement(player, hero, words); };
	const auto & doCheatResources = [&]() { cheatResources(player, words); };
	const auto & doCheatVictory = [&]() { cheatVictory(player); };
	const auto & doCheatDefeat = [&]() { cheatDefeat(player); };
	const auto & doCheatMapReveal = [&]() { cheatMapReveal(player, true); };
	const auto & doCheatMapHide = [&]() { cheatMapReveal(player, false); };
	const auto & doCheatRevealPuzzle = [&]() { cheatPuzzleReveal(player); };
	const auto & doCheatMaxLuck = [&]() { cheatMaxLuck(player, hero); };
	const auto & doCheatMaxMorale = [&]() { cheatMaxMorale(player, hero); };
	const auto & doCheatGiveScrolls = [&]() { cheatGiveScrolls(player, hero); };
	const auto & doCheatTheOne = [&]()
	{
		if(!hero)
			return;
		cheatMapReveal(player, true);
		cheatGiveArmy(player, hero, { "archangel", "5" });
		cheatMovement(player, hero, { });
		cheatFly(player, hero);
	};
	const auto & doCheatColorSchemeChange = [&](ColorScheme filter) { cheatColorSchemeChange(player, filter); };
	const auto & doCheatSkill = [&]() { cheatSkill(player, hero, words); };
	const auto & doCheatTeleport = [&]() { cheatTeleport(player, hero, words); };
	const auto & doCheatGiveGrail = [&]() { cheatGiveGrail(player, hero); };

	auto getCheatKey = [this](const std::string& cheat) {
		for (const auto& [category, structNode] : cheatConfig.Struct())
		{
			for (const auto& [key, node] : structNode.Struct())
			{
				for (const auto& v : node.Vector())
				{
					if (boost::to_lower_copy(v.String()) == cheat)
						return key;
				}
			}
		}
		return std::string("");
	};
	auto key = getCheatKey(cheatName);

	std::map<std::string, std::function<void()>> callbacks = {
		{"giveArchangel",      [&] () {doCheatGiveArmyFixed({ "archangel",        "5" });} },
		{"giveBlackKnight",    [&] () {doCheatGiveArmyFixed({ "blackKnight",     "10" });} },
		{"giveCrystalDragon",  [&] () {doCheatGiveArmyFixed({ "crystalDragon", "5000" });} },
		{"giveAzureDragon",    [&] () {doCheatGiveArmyFixed({ "azureDragon",   "5000" });} },
		{"giveFairieDragon",   [&] () {doCheatGiveArmyFixed({ "fairieDragon",  "5000" });} },
		{"giveArmy",           doCheatGiveArmyCustom                                       },
		{"giveSpells",         doCheatGiveSpells                                           },
		{"buildTown",          doCheatBuildTown                                            },
		{"giveMachines",       doCheatGiveMachines                                         },
		{"giveArtifacts",      doCheatGiveArtifacts                                        },
		{"levelup",            doCheatLevelup                                              },
		{"experience",         doCheatExperience                                           },
		{"movement",           doCheatMovement                                             },
		{"resources",          doCheatResources                                            },
		{"defeat",             doCheatDefeat                                               },
		{"victory",            doCheatVictory                                              },
		{"mapReveal",          doCheatMapReveal                                            },
		{"mapHide",            doCheatMapHide                                              },
		{"revealPuzzle",       doCheatRevealPuzzle                                         },
		{"maxLuck",            doCheatMaxLuck                                              },
		{"maxMorale",          doCheatMaxMorale                                            },
		{"god",                doCheatTheOne                                               },
		{"giveScrolls",        doCheatGiveScrolls                                          },
		{"color",              [&] () {doCheatColorSchemeChange(ColorScheme::H2_SCHEME);}  },
		{"gray",               [&] () {doCheatColorSchemeChange(ColorScheme::GRAYSCALE);}  },
		{"skill",              doCheatSkill                                                },
		{"teleport",           doCheatTeleport                                             },
		{"grail",              doCheatGiveGrail                                            },
	};

	assert(callbacks.count(key));
	if (callbacks.count(key))
		callbacks.at(key)();
}

void PlayerMessageProcessor::sendSystemMessage(GameConnectionID connectionID, const MetaString & message)
{
	SystemMessage sm;
	sm.text = message;
	gameHandler->gameServer().sendPack(sm, connectionID);
}

void PlayerMessageProcessor::sendSystemMessage(GameConnectionID connectionID, const std::string & message)
{
	MetaString str;
	str.appendRawString(message);
	sendSystemMessage(connectionID, str);
}

void PlayerMessageProcessor::broadcastSystemMessage(MetaString message)
{
	SystemMessage sm;
	sm.text = message;
	gameHandler->gameServer().applyPack(sm);
}

void PlayerMessageProcessor::broadcastSystemMessage(const std::string & message)
{
	MetaString str;
	str.appendRawString(message);
	broadcastSystemMessage(str);
}

void PlayerMessageProcessor::broadcastMessage(PlayerColor playerSender, const std::string & message)
{
	PlayerMessageClient temp_message(playerSender, message);
	gameHandler->sendAndApply(temp_message);
}
