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
// The same; on a refusal, when outReason is not NULL and *outReason is NULL, sets *outReason to a
// short reason for display, which the caller releases.
Boolean								IsPluginAdmittedWithReason(CFURLRef inPluginURLRef, CFStringRef *outReason);
// The signature check itself, with the rule given: all architectures, nested code, strict, no symlinks out of the bundle.
Boolean								IsPluginSignatureAcceptable(CFURLRef inPluginURLRef, Boolean inRequireNotarizedDeveloperID);
ContextualMenuInterfaceStruct **	LoadPlugin(CFURLRef inPluginURLRef);
// The same; when the plug-in is not loaded, sets *outReason as IsPluginAdmittedWithReason does,
// for a refusal or for a plug-in that does not load or is not a contextual menu plug-in.
ContextualMenuInterfaceStruct **	LoadPluginWithReason(CFURLRef inPluginURLRef, CFStringRef *outReason);
ContextualMenuInterfaceStruct **	FindLoadedPlugin(const LoadedPlugin* inLoadedPluginChain, CFURLRef inPluginURLRef);
LoadedPlugin*						AddLoadedPluginToChain(LoadedPlugin* inLoadedPluginChain, CFURLRef inPluginURLRef, ContextualMenuInterfaceStruct **inInterface);
void								ReleaseLoadedPluginChain(LoadedPlugin* inLoadedPluginChain);


#ifdef __cplusplus
}
#endif


