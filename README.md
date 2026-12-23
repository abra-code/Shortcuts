# Shortcuts
![Shortcuts Icon](Icon/Shortcuts-macOS-256x256@1x.png)  
Abracode Shortcuts - macOS app to load and execute contextual menu plugins

**[See how Shortcuts and Command Workshop work together - an interactive presentation](https://abracode.com/Projects/CommandWorkshop/#shortcuts)**

## Contextual menu plug-ins

Abracode Shortcuts loads contextual menu plug-ins (`.plugin` bundles) from one folder only:

    /Library/Contextual Menu Items

Installing there needs an administrator password, which is the point: a plug-in runs inside ShortcutObserver, which holds the Accessibility and Automation permissions you granted. Since version 2.3, `~/Library/Contextual Menu Items` in your home folder is no longer searched, because any program running as you can write there. If you kept a plug-in there, install it into `/Library/Contextual Menu Items` (for OnMyCommandCM, with its installer package); your shortcuts for it keep working.

A plug-in also has to be code signed, and checked:

- The release of Abracode Shortcuts, signed with a Developer ID, loads only plug-ins signed with a Developer ID (from any developer) and notarized by Apple. A plug-in installed from a notarized installer package, or carrying a stapled ticket, meets this.
- A copy of Abracode Shortcuts you build yourself, with an ad hoc or other local signature, loads plug-ins with any valid signature, ad hoc included, so that locally built plug-ins can be tested.
- Either way, an unsigned plug-in, or one modified after signing, is not loaded.

Plug-ins are loaded when they are first needed, not at launch: ShortcutObserver loads one when a hot key or the menu calls for it, and the Shortcuts editor loads them when you open one of its pop-ups of commands. The same checks apply in both.

A plug-in that is not loaded is named in the system log with the reason. To see the refusals of the last hour:

    log show --last 1h --predicate 'eventMessage CONTAINS "Contextual menu plug-in not loaded"'
