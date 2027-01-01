-- Luanti
-- Copyright (C) 2026 rubenwardy
-- SPDX-License-Identifier: LGPL-2.1-or-later

local DONATE_URL = "https://www.luanti.org/donate/?utm_source=luanti&utm_medium=mainmenu&utm_campaign=donation_nag"
local DAY = 24 * 3600
local NAG_DELAY = 14 * DAY

local function get_formspec()
	local project = core.get_version().project
	local markup = table.concat({
		-- TRANSLATORS: $1 = name of the engine
		"<big>", hgettext("Support $1", project), "</big>\n",
		-- TRANSLATORS: $1 = name of the engine
		hgettext("$1 is free and open source software, developed by volunteers in their spare time.",
				project), "\n\n",
		hgettext("If you enjoy using it, please consider donating. Donations help pay for " ..
				"development, outreach, servers, and other infrastructure."),
	})

	return table.concat({
		"formspec_version[6]",
		"size[12.8,7]",
		"hypertext[0.375,0.375;12.05,5.2;text;", core.formspec_escape(markup), "]",
		"container[0.375,5.825]",
		"style[donation_nag_donate;bgcolor=green]",
		"button[0,0;5.9,0.8;donation_nag_donate;", fgettext("Donate"), "]",
		"button[6.15,0;5.9,0.8;donation_nag_dismiss;", fgettext("No thanks"), "]",
		"container_end[]",
	})
end

local function buttonhandler(this, fields)
	if fields.donation_nag_donate then
		core.open_url(DONATE_URL)
		cache_settings:set_bool("donation_nag_answered", true)
		this:delete()
		return true
	end

	if fields.donation_nag_dismiss then
		cache_settings:set_bool("donation_nag_answered", true)
		this:delete()
		return true
	end

	return false
end

local function eventhandler(event)
	if event == "DialogShow" then
		mm_game_theme.set_engine()
		return true
	end

	return false
end

local function create_donation_nag_dlg()
	return dialog_create("dlg_donation_nag", get_formspec, buttonhandler, eventhandler)
end

function check_donation_nag(parent)
	if not core.settings:get_bool("donation_nag", false) then
		return parent
	end

	local first_launch = tonumber(cache_settings:get("first_launch_time"))
	if not first_launch then
		cache_settings:set("first_launch_time", tostring(os.time()))
		return parent
	end

	if os.time() - first_launch < NAG_DELAY or
			cache_settings:get_bool("donation_nag_answered") then
		return parent
	end

	local dlg = create_donation_nag_dlg()
	dlg:set_parent(parent)
	parent:hide()
	dlg:show()
	ui.update()

	return dlg
end
