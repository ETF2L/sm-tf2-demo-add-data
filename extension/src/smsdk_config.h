// Copyright 2026 ETF2L Contributors, Dave
//
// SourceMod extension configuration of demoadddata.
#ifndef _INCLUDE_SOURCEMOD_EXTENSION_CONFIG_H_
#define _INCLUDE_SOURCEMOD_EXTENSION_CONFIG_H_

#define SMEXT_CONF_NAME			"Demo Add Data"
#define SMEXT_CONF_DESCRIPTION	"Lets plugins add records, game events and entity poses to SourceTV demos"
#define SMEXT_CONF_VERSION		"1.0.0"
#define SMEXT_CONF_AUTHOR		"ETF2L Contributors, Dave"
#define SMEXT_CONF_URL			"https://github.com/etf2l/tf2-demo-add-data"
#define SMEXT_CONF_LOGTAG		"DEMODATA"
#define SMEXT_CONF_LICENSE		"GPL"
#define SMEXT_CONF_DATESTRING	__DATE__

#define SMEXT_LINK(name) SDKExtension *g_pExtensionIface = name;

#define SMEXT_CONF_METAMOD

#define SMEXT_ENABLE_FORWARDSYS
#define SMEXT_ENABLE_HANDLESYS
#define SMEXT_ENABLE_GAMECONF
#define SMEXT_ENABLE_PLAYERHELPERS

#endif // _INCLUDE_SOURCEMOD_EXTENSION_CONFIG_H_
