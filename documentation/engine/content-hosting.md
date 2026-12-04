# Hosting Gecko content on Windows

The WinUI Window owns the visible top-level window. Gecko keeps its own
hidden `nsWindow` on the Gecko thread as a proxy. Gecko posts window requests
to the shell. The shell applies them on its owning thread and reports the
resulting window state back to Gecko.

On the hardware compositor path, Gecko presents through a compositor child
window under the shell. The WinUI chrome and Gecko content reach Windows
composition independently on that path. With software rendering Gecko draws
into the page input child when present, or the shell window otherwise. The
shell provides geometry, visibility and clipping. Gecko owns the rendering
surfaces and recreates them as needed. The shell transport carries no
recurring page frames.

In the process route, a dedicated thread in the engine owns the page input
child window. The child receives input in the page area and forwards it to
Gecko. Its owner applies the shape and cursor and registers for touch. The
page's text input uses a local text store and an asynchronous exchange of
edits, acknowledgements and geometry with Gecko. The input session bounds
what can be applied after focus changes.

Gecko owns its popups through the proxy. For popup dismissal, Gecko uses
the visible shell's state and receives posted input from the host. A press
on eligible native chrome follows the normal outside-click rules, including
the popup anchor exception. A press on a proxy-owned popup can return
keyboard focus to the shell's page child while keeping the shell active.

## Testing

In a prepared source tree, run
`cargo test --manifest-path native/ShellCore/Cargo.toml --lib page_input::`
for edit ordering, session invalidation and stale geometry rejection. On
Windows, use a patched build to check page clipping and input while resizing,
maximizing, minimizing and restoring the window. Open a Gecko popup, click
its anchor and then try an outside click. Check where typing goes after
dismissal. Exercise the process and retained in-process routes. Check live
IME composition and focus across page and chrome on the running browser.
