/*
 *  PluginLoading.c
 *  Shortcuts
 *
 *  Created by Tom on 2/20/05.
 *  Copyright 2005 Abracode. All rights reserved.
 *
 */

#include "PluginLoading.h"
#include <CoreFoundation/CFPlugInCOM.h>
#include <Security/Security.h>
#include <dispatch/dispatch.h>
#include <os/log.h>
#include <limits.h>

// A Developer ID Application signature: Apple's anchor, the Developer ID
// intermediate (1.2.840.113635.100.6.2.6) and the Developer ID Application
// leaf (1.2.840.113635.100.6.1.13). Any team.
static CFStringRef const kDeveloperIDRequirementText =
	CFSTR("anchor apple generic and certificate 1[field.1.2.840.113635.100.6.2.6] exists and certificate leaf[field.1.2.840.113635.100.6.1.13] exists");

// The same, notarized as well: what a Developer ID signed host asks of a plug-in.
// Notarization is looked up in a stapled ticket, in the tickets the system keeps
// for software it has assessed (an installed notarized package records them), or
// over the network.
static CFStringRef const kNotarizedDeveloperIDRequirementText =
	CFSTR("anchor apple generic and certificate 1[field.1.2.840.113635.100.6.2.6] exists and certificate leaf[field.1.2.840.113635.100.6.1.13] exists and notarized");

typedef enum HostSigningPolicy
{
	kHostSigningPolicy_Unknown = 0,	//the host's own signature could not be checked: refuse every plug-in
	kHostSigningPolicy_Local,		//host not signed with a Developer ID: any valid signature, ad hoc included
	kHostSigningPolicy_DeveloperID	//host signed with a Developer ID: plug-ins must be too, and notarized
} HostSigningPolicy;

static dispatch_once_t sSigningPolicyOnce;
static HostSigningPolicy sHostSigningPolicy = kHostSigningPolicy_Unknown;
static SecRequirementRef sDeveloperIDRequirement = NULL;//kept for the lifetime of the process
static SecRequirementRef sNotarizedDeveloperIDRequirement = NULL;//kept for the lifetime of the process

//hands a failure reason back to a caller that asked for one; the first reason wins
static void
SetPluginFailureReason(CFStringRef *outReason, const char *inReason)
{
	if( (outReason != NULL) && (*outReason == NULL) )
		*outReason = CFStringCreateWithCString(kCFAllocatorDefault, inReason, kCFStringEncodingUTF8);
}

static void
LogPluginRefusal(CFURLRef inPluginURLRef, const char *inReason, OSStatus inStatus, CFStringRef *outReason)
{
	SetPluginFailureReason(outReason, inReason);

	char pluginPath[PATH_MAX];
	if( !CFURLGetFileSystemRepresentation(inPluginURLRef, true, (UInt8 *)pluginPath, sizeof(pluginPath)) )
		strlcpy(pluginPath, "(path not representable)", sizeof(pluginPath));

	char statusText[256];
	statusText[0] = 0;
	CFStringRef statusString = SecCopyErrorMessageString(inStatus, NULL);
	if(statusString != NULL)
	{
		if( !CFStringGetCString(statusString, statusText, sizeof(statusText), kCFStringEncodingUTF8) )
			statusText[0] = 0;
		CFRelease(statusString);
	}

	os_log_error(OS_LOG_DEFAULT, "Contextual menu plug-in not loaded: %{public}s: %{public}s (%d %{public}s)",
				pluginPath, inReason, (int)inStatus, statusText);
}

static void
InitHostSigningPolicy(void *inUnused)
{
	(void)inUnused;
	SecRequirementRef requirement = NULL;
	OSStatus status = SecRequirementCreateWithString(kDeveloperIDRequirementText, kSecCSDefaultFlags, &requirement);
	if( (status != errSecSuccess) || (requirement == NULL) )
	{
		os_log_error(OS_LOG_DEFAULT, "Contextual menu plug-ins disabled: the Developer ID requirement could not be created (%d)", (int)status);
		return;
	}
	sDeveloperIDRequirement = requirement;

	SecRequirementRef notarizedRequirement = NULL;
	status = SecRequirementCreateWithString(kNotarizedDeveloperIDRequirementText, kSecCSDefaultFlags, &notarizedRequirement);
	if( (status != errSecSuccess) || (notarizedRequirement == NULL) )
	{
		os_log_error(OS_LOG_DEFAULT, "Contextual menu plug-ins disabled: the notarization requirement could not be created (%d)", (int)status);
		return;
	}
	sNotarizedDeveloperIDRequirement = notarizedRequirement;

	SecCodeRef selfCode = NULL;
	status = SecCodeCopySelf(kSecCSDefaultFlags, &selfCode);
	if( (status != errSecSuccess) || (selfCode == NULL) )
	{
		os_log_error(OS_LOG_DEFAULT, "Contextual menu plug-ins disabled: this application's own signature could not be read (%d)", (int)status);
		return;
	}

	status = SecCodeCheckValidity(selfCode, kSecCSDefaultFlags, requirement);
	CFRelease(selfCode);

	if(status == errSecSuccess)
	{
		sHostSigningPolicy = kHostSigningPolicy_DeveloperID;
	}
	else if(status == errSecCSReqFailed)
	{//validly signed, but not with a Developer ID: a local build
		sHostSigningPolicy = kHostSigningPolicy_Local;
	}
	else
	{//do not let a failed self check relax the rule
		os_log_error(OS_LOG_DEFAULT, "Contextual menu plug-ins disabled: this application's own signature does not verify (%d)", (int)status);
	}
}

static Boolean
CheckPluginSignature(CFURLRef inPluginURLRef, Boolean inRequireNotarizedDeveloperID, CFStringRef *outReason)
{
	if(inPluginURLRef == NULL)
		return false;

	SecRequirementRef requirement = NULL;
	if(inRequireNotarizedDeveloperID)
	{
		dispatch_once_f(&sSigningPolicyOnce, NULL, InitHostSigningPolicy);
		requirement = sNotarizedDeveloperIDRequirement;
		if( (requirement == NULL) || (sDeveloperIDRequirement == NULL) )
		{
			LogPluginRefusal(inPluginURLRef, "the Developer ID and notarization requirements are not available", errSecCSInternalError, outReason);
			return false;
		}
	}

	SecStaticCodeRef pluginCode = NULL;
	OSStatus status = SecStaticCodeCreateWithPath(inPluginURLRef, kSecCSDefaultFlags, &pluginCode);
	if( (status != errSecSuccess) || (pluginCode == NULL) )
	{
		LogPluginRefusal(inPluginURLRef, "its code could not be opened", status, outReason);
		return false;
	}

	//every architecture, nested code (frameworks, helpers) and strict bundle structure;
	//no symlinks that leave the bundle (a sealed link to an outside framework seals only
	//the link, so dyld would load whatever unsigned code sits at the target)
	SecCSFlags checkFlags = kSecCSCheckAllArchitectures | kSecCSCheckNestedCode | kSecCSStrictValidate | kSecCSRestrictSymlinks;
	status = SecStaticCodeCheckValidity(pluginCode, checkFlags, requirement);

	if(status == errSecSuccess)
	{
		CFRelease(pluginCode);
		return true;
	}

	//the requirement has two halves; say which one failed. The requirement is checked
	//before the contents, so a failed requirement can also hide a broken signature.
	OSStatus developerIDStatus = errSecCSReqFailed;
	if( (status == errSecCSReqFailed) && inRequireNotarizedDeveloperID )
		developerIDStatus = SecStaticCodeCheckValidity(pluginCode, checkFlags, sDeveloperIDRequirement);
	CFRelease(pluginCode);

	if(status == errSecCSUnsigned)
		LogPluginRefusal(inPluginURLRef, "it is not code signed", status, outReason);
	else if( (status == errSecCSReqFailed) && (developerIDStatus == errSecSuccess) )
		LogPluginRefusal(inPluginURLRef, "it is signed with a Developer ID but not notarized, which this signed release requires", status, outReason);
	else if( (status == errSecCSReqFailed) && (developerIDStatus == errSecCSReqFailed) )
		LogPluginRefusal(inPluginURLRef, "it is not signed with a Developer ID, which this signed release requires", status, outReason);
	else if(status == errSecCSReqFailed)
		LogPluginRefusal(inPluginURLRef, "its code signature does not verify", developerIDStatus, outReason);
	else
		LogPluginRefusal(inPluginURLRef, "its code signature does not verify", status, outReason);
	return false;
}

//the admission rule: a Developer ID signed host loads only notarized, Developer ID signed plug-ins;
//any other host loads plug-ins with any valid signature, ad hoc included
Boolean
IsPluginSignatureAcceptable(CFURLRef inPluginURLRef, Boolean inRequireNotarizedDeveloperID)
{
	return CheckPluginSignature(inPluginURLRef, inRequireNotarizedDeveloperID, NULL);
}

Boolean
IsPluginAdmitted(CFURLRef inPluginURLRef)
{
	return IsPluginAdmittedWithReason(inPluginURLRef, NULL);
}

Boolean
IsPluginAdmittedWithReason(CFURLRef inPluginURLRef, CFStringRef *outReason)
{
	dispatch_once_f(&sSigningPolicyOnce, NULL, InitHostSigningPolicy);
	switch(sHostSigningPolicy)
	{
		case kHostSigningPolicy_DeveloperID:
			return CheckPluginSignature(inPluginURLRef, true, outReason);
		case kHostSigningPolicy_Local:
			return CheckPluginSignature(inPluginURLRef, false, outReason);
		case kHostSigningPolicy_Unknown:
		default:
			LogPluginRefusal(inPluginURLRef, "this application's signing state is unknown", errSecCSInternalError, outReason);
			return false;
	}
}

//load and return plugin interface
ContextualMenuInterfaceStruct **
LoadPlugin(CFURLRef inPluginURLRef)
{
	return LoadPluginWithReason(inPluginURLRef, NULL);
}

//the same, and when the plug-in is not loaded, a short reason for display (the caller releases it)
ContextualMenuInterfaceStruct **
LoadPluginWithReason(CFURLRef inPluginURLRef, CFStringRef *outReason)
{
	CFArrayRef factories = NULL;
	CFUUIDRef factoryID = NULL;
	IUnknownVTbl **iunknown = NULL;
	ContextualMenuInterfaceStruct **interface = NULL;

	//checked here, right before any of the plug-in's code is loaded
	if( !IsPluginAdmittedWithReason(inPluginURLRef, outReason) )
		return NULL;

	// Create a CFPlugin using the URL.
	// This step causes the plug-in's types and factories to be
	// registered with the system.
	// Note that the plug-in's code is not loaded unless the plug-in
	// is using dynamic registration.

	CFPlugInRef plugin = CFPlugInCreate(kCFAllocatorDefault, inPluginURLRef);
	//never release this plugin, keep it for the lifetime of our app
	if(plugin == NULL)
	{
		printf("\nLoadPlugin: Failed to CFPlugInCreate.");
		SetPluginFailureReason(outReason, "it could not be opened as a plug-in");
		return NULL;
	}
	
	// See if this plug-in implements the Test type.
	factories = CFPlugInFindFactoriesForPlugInTypeInPlugIn(kContextualMenuTypeID, plugin);
	if(factories == NULL)
	{
		printf("\nLoadPlugin: Failed to CFPlugInFindFactoriesForPlugInTypeInPlugIn.\n");
		SetPluginFailureReason(outReason, "it is not a contextual menu plug-in");
		return NULL;
	}

	if( CFArrayGetCount(factories) == 0 )
	{
		printf("\nLoadPlugin: CFPlugInFindFactoriesForPlugInTypeInPlugIn found 0 factories\n");
		SetPluginFailureReason(outReason, "it is not a contextual menu plug-in");
		CFRelease(factories);
		return NULL;
	}
	
	// attempt to get the IUnknown interface.
	// Get the factory ID for the first location in the array of IDs.
	factoryID = (CFUUIDRef)CFArrayGetValueAtIndex(factories, 0);

	if(factoryID == NULL)
	{
		printf("\nLoadPlugin: Failed. First factory is null\n");
		SetPluginFailureReason(outReason, "it is not a contextual menu plug-in");
		CFRelease(factories);
		return NULL;
	}

	// Use the factory ID to get an IUnknown interface.
	// Here the code for the PlugIn is loaded.
	iunknown = (IUnknownVTbl **)CFPlugInInstanceCreate(kCFAllocatorDefault, factoryID, kContextualMenuTypeID);

	CFRelease(factories);
	factoryID = NULL;

	if (iunknown == NULL)
	{
		printf("\nLoadPlugin: Failed to CFPlugInInstanceCreate.\n");
		SetPluginFailureReason(outReason, "its code could not be loaded");
		return NULL;
	}

	// If this is an IUnknown interface, query for the CM plugin interface.
	(*iunknown)->QueryInterface(iunknown,
				CFUUIDGetUUIDBytes(kContextualMenuInterfaceID),
				(LPVOID *)(&interface));

	// Done with IUnknown.
	(*iunknown)->Release(iunknown);

	//indeed it is a CM plugin interface
	if(interface == NULL)
	{
		printf("\nLoadPlugin: Failed to find CM plugin interface.\n");
		SetPluginFailureReason(outReason, "it does not offer the contextual menu interface");
	}
	else if( (*interface == NULL) ||
			((*interface)->ExamineContext == NULL) ||
			((*interface)->HandleSelection == NULL) ||
			((*interface)->PostMenuCleanup == NULL) )
	{//the host calls these three without further checks
		printf("\nLoadPlugin: CM plugin interface lacks a required function. Not using it.\n");
		SetPluginFailureReason(outReason, "its contextual menu interface is incomplete");
		interface = NULL;
	}


	// This causes the plug-in's code to be unloaded.
	//never release the plugin becuase bundles with Obj-C code cannot be unloaded and will crash
	//(*interface)->Release(interface);

	// Memory for the plug-in is deallocated here.
	//never release the plugin becuase bundles with Obj-C code cannot be unloaded and will crash
	//CFRelease(plugin);

	return interface;
}

ContextualMenuInterfaceStruct **
FindLoadedPlugin(const LoadedPlugin* inLoadedPluginChain, CFURLRef inPluginURLRef)
{
	const LoadedPlugin*currPlug = inLoadedPluginChain;
	while(currPlug != NULL)
	{
		if( (currPlug->pluginURL != NULL) &&
			(currPlug->interface != NULL) &&
			CFEqual(currPlug->pluginURL, inPluginURLRef) )
		{
			return currPlug->interface;
		}
		currPlug = currPlug->prevPlugin;
	}
	return NULL;
}

LoadedPlugin*
AddLoadedPluginToChain(LoadedPlugin* inLoadedPluginChain, CFURLRef inPluginURLRef, ContextualMenuInterfaceStruct **inInterface)
{
	LoadedPlugin *newHead = malloc(sizeof(LoadedPlugin));
	if(newHead == NULL)
		return inLoadedPluginChain;
	newHead->pluginURL = inPluginURLRef;
	CFRetain(newHead->pluginURL);
	newHead->interface = inInterface;
	newHead->prevPlugin = inLoadedPluginChain;//attach the tail
	return newHead;//now the new plug is the head
}

void
ReleaseLoadedPluginChain(LoadedPlugin* inLoadedPluginChain)
{
	LoadedPlugin* currPlug = inLoadedPluginChain;
	LoadedPlugin* tempPlug;
	while(currPlug != NULL)
	{
		if(currPlug->pluginURL != NULL)
			CFRelease(currPlug->pluginURL);
		
		//never release the interface becuase we may crash: currPlug->interface
		tempPlug = currPlug;
		currPlug = currPlug->prevPlugin;
		free(tempPlug);
	}
}
