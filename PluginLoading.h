/*
 *  PluginLoading.h
 *  Shortcuts
 *
 *  Created by Tom on 2/20/05.
 *  Copyright 2005 Abracode. All rights reserved.
 *
 */

#include <Carbon/Carbon.h>

#ifdef __cplusplus
extern "C" {
#endif


typedef struct LoadedPlugin
{
	CFURLRef pluginURL;//we own it, retained
	ContextualMenuInterfaceStruct **interface;//owned but never released, we keep it till we die
	struct LoadedPlugin *prevPlugin;
} LoadedPlugin;

// LoadPlugin loads a plug-in only when IsPluginAdmitted accepts it: a host signed with a
// Developer ID admits only plug-ins validly signed with a Developer ID and notarized; any
// other host admits plug-ins with any valid signature, ad hoc included. Refusals go to the
// system log.
Boolean								IsPluginAdmitted(CFURLRef inPluginURLRef);
// The signature check itself, with the rule given: all architectures, nested code, strict, no symlinks out of the bundle.
Boolean								IsPluginSignatureAcceptable(CFURLRef inPluginURLRef, Boolean inRequireNotarizedDeveloperID);
ContextualMenuInterfaceStruct **	LoadPlugin(CFURLRef inPluginURLRef);
ContextualMenuInterfaceStruct **	FindLoadedPlugin(const LoadedPlugin* inLoadedPluginChain, CFURLRef inPluginURLRef);
LoadedPlugin*						AddLoadedPluginToChain(LoadedPlugin* inLoadedPluginChain, CFURLRef inPluginURLRef, ContextualMenuInterfaceStruct **inInterface);
void								ReleaseLoadedPluginChain(LoadedPlugin* inLoadedPluginChain);


#ifdef __cplusplus
}
#endif


