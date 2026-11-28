/*
 * ModifierMenu.h, part of VCMI engine
 *
 * Authors: listed in file AUTHORS in main folder
 *
 * License: GNU General Public License v2.0 or later
 * Full text of license available in license.txt file, in main folder
 *
 */
#pragma once

#include "../gui/InterfaceObjectConfigurable.h"
#include "../../lib/constants/EntityIdentifiers.h"

/// In-game cheat menu. All actions are translated into server-side !mod commands.
class ModifierMenu : public InterfaceObjectConfigurable
{
public:
	ModifierMenu(bool battleMode, BattleID battleID = BattleID::NONE);

private:
	BattleID battleID;
	std::string currentCommand;

	void sendCommand(const std::string & command);
	void openTab(int index);
};
