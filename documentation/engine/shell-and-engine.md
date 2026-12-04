# Shell and engine processes

In the Windows process route, the shell owns the visible WinUI Window and
native chrome. Firefox owns profiles, browser state, policy and Gecko's
rendering. The shell sends user intent to Firefox, and Firefox publishes
outcomes and presentation state back to the shell. The engine's page input
and compositor attach to the visible window as described in
[Content hosting](content-hosting.md).

Windows development builds default to the process route. Firefox confirms
profile routing before the startup window is shown. The visible startup
address field can accept a draft while the browser is still starting. A
later layout check can block handoff to the live browser, for example when
vertical tabs are enabled. Saved host opt-outs can route the launch to stock
Firefox. Set `FENN_NATIVE_SHELL_PROCESS=0` for a launch to select the retained
in-process native route. Windows release configurations default to that route.

The split lets the living peer recover after an unexpected exit. When the
shell is lost, Firefox can replace it and rebind the surviving browser
windows. When Firefox is lost, the shell can keep eligible windows while a
replacement engine restores the profile. The new peer authenticates on a
fresh connection. Rebind and readiness checks complete before affected
windows accept live input again. Recovery has a bounded attempt budget.
A rejected or exhausted shell replacement can return the surviving browser
to stock windows. An exhausted engine replacement leaves a recovery surface
where the user can close the window or retry when the budget permits.

## Testing

With a patched Windows development build and a disposable profile, verify
that the default launch has separate shell and Firefox processes. Launch
with the in-process override and verify that the native window still opens.
Check that disabling the native host in the profile opens stock Firefox.

In the process route, test unexpected shell loss and unexpected engine loss
separately. After each recovery, check window ownership, page display, focus
and a fresh browser command. Verify that closing the last window during
recovery stops relaunch and that a stale action from the old endpoint
cannot affect the replacement.
