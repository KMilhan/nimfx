# Memory ownership and validation

Nimfx uses GLib ownership facilities with its existing C toolchains. Selecting
C23 alone does not give pointers ownership, bounds checks, or automatic cleanup.
The supported GLib minimum is 2.72. GCC and Clang support the cleanup extensions
used by `g_autoptr` and `g_autofree`.

## Ownership rules

- Initialize owned local resources to `NULL`. Use `g_autoptr` for objects,
  errors, messages, and results. Use `g_autofree` for allocated strings.
- Transfer ownership explicitly with `g_steal_pointer`. Do not put borrowed
  pointers in automatic cleanup variables without first acquiring a reference.
- Allocate arrays with `g_new0(Type, count)` or `g_malloc0_n`. Include the
  terminator in the element count. Avoid hand-written byte-size arithmetic.
- Use `g_clear_object` and `g_clear_pointer` for owned fields. Clearing the
  field before running its destructor makes recursive teardown predictable.
- Each input context owns its engines, and each engine belongs to one context.
  An engine keeps the text that is being composed, so contexts never share one.
- Back references to servers, connections, focused contexts, and candidate
  targets are weak. Take a local strong reference before a callback can release
  the owner.
- Treat signal emission as a reentrancy point, because a handler of the program
  can call Nimfx again. Hold every object needed after the call. Do not keep a
  collection iterator across such calls when callbacks can mutate that
  collection.
- Do not run a main loop inside a function that waits for the server. The client
  library reads the reply itself, and calls the handlers of the program after it
  has released the mutex of the connection.
- Copy replacement values before freeing old fields when the input may alias
  those fields. Keep a local snapshot when callbacks can replace them again.
- Disconnect callbacks before releasing their receiver. Release object
  relationships in `dispose`; keep it safe to call more than once. Do not drain
  arbitrary queued callbacks while a toolkit context is being destroyed.
- Keep wire values separate from native types. Copy unaligned integers with
  `memcpy`; X11 `Window` is not the wire's 32-bit `CARD32` on 64-bit systems.
- Read received messages only with the `NimfxReader` functions. They check the
  length and the UTF-8 of each value. A broken connection ends a pending wait.

`nimfx_channel_send` takes ownership of the message, and `nimfx_channel_take`
gives it to the caller, who frees it with `nimfx_message_free`.

Dynamic `GTypeModule` instances remain registered for the process lifetime.
They are not ordinary temporary module handles. GTK radio groups are borrowed
lists owned by their widgets and must not be freed by settings code.

## Checks

Run from the repository root with Podman available:

```sh
bash tests/memory/run.sh ubuntu sanitize
bash tests/memory/run.sh arch sanitize
bash tests/memory/run.sh ubuntu analyze
bash tests/memory/run.sh arch analyze
```

The default commands refresh their distribution base. Arch uses `archlinux:latest`
and a full package upgrade. `REUSE_BASE=1` reuses an existing
`nimfx-mozc-<distribution>:test` image for local iteration. Reused images do not
establish that distribution packages are current.

Builds, source, and test profiles stay inside the images and containers. Runtime
containers have no network, no host display, no host input configuration, and no
Linux capabilities. Results are copied to `build/memory-<distribution>-<mode>-*/`.
The directory includes build logs, runtime logs, package versions, and screenshots.

The sanitizer mode instruments Nimfx, its enabled modules, and the toolkit probes
with AddressSanitizer and UndefinedBehaviorSanitizer. LeakSanitizer runs at normal
process exit. The analysis mode runs GCC `-fanalyzer` over enabled C code and
fails on analyzer diagnostics. Both modes reject implicit function declarations,
incompatible pointer types, and invalid return types. `make check` runs in both.

`make check` finds some of these errors without a sanitizer too. It sets
`GLIBC_TUNABLES`, and glibc then overwrites freed memory. A test that reads such memory
finds other contents and fails.

The GitHub Actions memory matrix runs both modes on Ubuntu and Arch. Any failing
matrix entry fails the workflow; logs are uploaded even after failure.

| Area | Regression coverage |
| --- | --- |
| Protocol | Malformed, truncated and oversized messages, unaligned data, partial reads and writes, servers that hang or have another version |
| Client/server lifetime | Repeated simultaneous contexts, concurrent client threads, owner release inside commit, disconnect during composition, engine removal during composition |
| Engines | Hangul method-list allocation/destruction; Mozc parser, helper protocol, recovery, and conversion |
| GTK3/GTK4/Qt5/Qt6 | Composition, cancellation, focus transfer, candidate clicks/paging/position, helper restart, graceful client/server destruction |
| XIM | Setup and connected/disconnected clients during server shutdown |
| Wayland | Composition, popup and password fields with a mock compositor, a compositor that ends, repeated starts without an input method protocol |
| Settings | Window creation, keyboard focus navigation, graceful close, schema ownership |

## Exceptions and limits

`tests/memory/lsan.supp` records two leak exceptions: the Fontconfig caches, and
the screen of Qt 5's offscreen platform, which only a unit test uses. There are
no blanket GLib, GTK, allocator, or Nimfx suppressions. The sanitizer environment
starts no accessibility bridge, and GTK4 uses its test backend for accessibility
there. GTK4 also uses Cairo with GL/Vulkan disabled to avoid initializing unused
Mesa driver caches in Xvfb. GPU rendering and accessibility are outside this test.

The uninstrumented GTK module-cache utility needs
`verify_asan_link_order=0:detect_leaks=0` while loading instrumented modules.
That exception applies only to cache generation, not unit or runtime tests.

These checks are bug detectors, not a memory-safety proof. They do not cover
every engine input, hostile XIM packet, or arbitrary thread interleaving. The
[regression tests](../tests/regression/README.md) cover real Wayland compositors,
but without sanitizers.
Third-party libraries are not rebuilt with sanitizers.
Rime is built and analyzed, but disabled in the Mozc runtime profiles to avoid
unrelated first-run dictionary maintenance. Rime composition is not tested here.
