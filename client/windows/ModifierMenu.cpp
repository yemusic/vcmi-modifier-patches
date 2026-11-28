/*
 * ModifierMenu.cpp, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#include "StdInc.h"
#include "ModifierMenu.h"

#include <array>

#include "../../lib/filesystem/ResourcePath.h"
#include "../CServerHandler.h"
#include "../GameChatHandler.h"
#include "../GameEngine.h"
#include "../GameInstance.h"
#include "../gui/WindowHandler.h"
#include "../widgets/CTextInput.h"

ModifierMenu::ModifierMenu(bool battleMode, BattleID battleId)
	: InterfaceObjectConfigurable()
	, battleID(battleId)
{
	OBJECT_CONSTRUCTION;

	const JsonNode config(JsonPath::builtin("config/widgets/modifierMenu.json"));

	addCallback("commandText", std::function<void(std::string)>([this](const std::string & text) { currentCommand = text; }));
	addCallback("applyCommand", [this](int) { if(!currentCommand.empty()) sendCommand(currentCommand); });
	addCallback("closeModifier", [](int) { ENGINE->windows().popWindows(1); });

	addCallback("openHero", [this](int) { openTab(0); });
	addCallback("openArmy", [this](int) { openTab(1); });
	addCallback("openWorld", [this](int) { openTab(2); });
	addCallback("openBattle", [this](int) { openTab(3); });
	addCallback("openMisc", [this](int) { openTab(4); });

	const auto quick = [this](const std::string & name, const std::string & command)
	{
		addCallback(name, [this, command](int) { sendCommand(command); });
	};

	quick("modHeroAtk",   "!mod hero @ prim attack 20");
	quick("modHeroDef",   "!mod hero @ prim defense 20");
	quick("modHeroPow",   "!mod hero @ prim power 20");
	quick("modHeroKnow",  "!mod hero @ prim knowledge 20");
	quick("modHeroExp",   "!mod hero @ exp 100000");
	quick("modHeroLevel", "!mod hero @ level 5");
	quick("modHeroSkills", "!mod hero @ skill all 3");
	quick("modHeroSpells", "!mod hero @ spells all");
	quick("modHeroMorale", "!mod hero @ morale");
	quick("modHeroLuck",   "!mod hero @ luck");
	quick("modHeroMove",   "!mod hero @ move unlimited");
	quick("modHeroGrail",  "!mod hero @ grail");

	quick("modArmy0",     "!mod army @ slot 0 archangel 100");
	quick("modArmy1",     "!mod army @ slot 1 blackKnight 100");
	quick("modArmyClear", "!mod army @ slot 0 none 0");

	quick("modGold",      "!mod res @ gold 500000");
	quick("modWood",      "!mod res @ wood 100");
	quick("modReveal",    "!mod map @ reveal");
	quick("modPuzzle",    "!mod map @ puzzle");

	const std::string battleIdStr = std::to_string(battleID.getNum());
	quick("modWinAttacker",  "!mod battle " + battleIdStr + " win 0");
	quick("modWinDefender",  "!mod battle " + battleIdStr + " win 1");
	quick("modUnitSet",      "!mod battle " + battleIdStr + " set 1 100");
	quick("modUnitReplace",  "!mod battle " + battleIdStr + " replace 1 archangel 100");
	quick("modUnitAdd",      "!mod battle " + battleIdStr + " add 0 archangel 100 0");
	quick("modUnitRemove",   "!mod battle " + battleIdStr + " remove 1");

	quick("modCheatRes",    "vcmiresources 100");
	quick("modCheatMap",    "vcmimap");
	quick("modCheatGod",    "vcmigod");
	quick("modCheatArmy",   "vcmiarmy");
	quick("modCheatExp",    "vcmiexp");
	quick("modCheatSkills", "vcmiskill every 3");

	build(config);

	std::shared_ptr<CTextInput> input = widget<CTextInput>("commandInput");
	if(input)
	{
		input->setText("!mod hero @ prim attack 20");
		currentCommand = input->getText();
	}

	std::shared_ptr<CIntObject> background = widget<CIntObject>("background");
	if(background)
	{
		pos.w = background->pos.w;
		pos.h = background->pos.h;
		pos = center();
	}

	openTab(battleMode ? 3 : 0);
}

void ModifierMenu::sendCommand(const std::string & command)
{
	GAME->server().getGameChat().sendMessageGameplay(command);
}

void ModifierMenu::openTab(int index)
{
	static const std::array<std::string, 5> pages = {"pageHero", "pageArmy", "pageWorld", "pageBattle", "pageMisc"};
	for(const auto & page : pages)
	{
		std::shared_ptr<CIntObject> widgetPage = widget<CIntObject>(page);
		if(widgetPage)
			widgetPage->disable();
	}
	if(index >= 0 && index < static_cast<int>(pages.size()))
	{
		std::shared_ptr<CIntObject> selected = widget<CIntObject>(pages[index]);
		if(selected)
			selected->enable();
	}
}
