# Logic Analyzer V2 — RP2350 Firmware Audit

**Target:** Raspberry Pi Pico 2 (RP2350), non-turbo (200 MHz sys clock). Single-target tree after cleanup.
**Scope:** Everything under [`Firmware/LogicAnalyzer_V2/`](..). All citations resolve against the current, stripped tree.
**Audience:** The maintainer deciding what to harden, what to build, and what to leave alone.

---

## 1. Executive summary

The firmware is a tight, purpose-built capture engine built around RP2350 PIO + ping-pong DMA. The architecture is sound — the issues are almost entirely at the seams: the host protocol parser, cross-core flag hygiene, and unchecked SDK return codes. None of the defects are exotic; all are fixable without touching the PIO programs or the capture state machines.

The three issues worth fixing first:

1. **Unbounded host input drives a `uint8_t` write index into a 128-byte buffer** ([LogicAnalyzer.c:29-31, 88-101](../LogicAnalyzer.c#L29)). An attacker or glitchy cable can wrap the index and keep writing. The "overflow" branch triggers at 256 bytes — which is after the buffer has been written past for 128 bytes already.
2. **`CAPTURE_REQUEST` is a raw cast of host-supplied bytes with no length or integrity check** ([LogicAnalyzer.c:150](../LogicAnalyzer.c#L150)). Every field below the cast is attacker-controlled.
3. **Three `//TODO: CHECK` / `//TODO: HERE` markers sit on load-bearing arithmetic in the DMA completion path** ([LogicAnalyzer_Capture.c:198, 359, 414](../LogicAnalyzer_Capture.c#L198)). Unresolved `//TODO` on a sample-position calculation is a silent-corruption risk.

The medium-tier issues are missing `volatile` on cross-core flags, unchecked SDK return codes (`pio_remove_program`, `irq_remove_handler`, `pio_sm_unclaim`), and a `dma_claim_unused_channel(true)` that aborts the firmware instead of returning an error.

The RP2350 is under-used: one PIO block of three, no HSTX, no use of the expanded DMA channel pool, RISC-V target not exercised, no secure-boot posture. That's the feature-expansion surface.

---

## 2. Target & build profile

| Property | Value |
|---|---|
| MCU | RP2350 (Arm Cortex-M33, Arm mode — RISC-V not configured) |
| Board | Raspberry Pi Pico 2 |
| SDK | Pico SDK 2.0.0, toolchain `13_2_Rel1`, picotool 2.0.0 ([CMakeLists.txt:18-20](../CMakeLists.txt#L18-L20)) |
| System clock | 200 MHz via `set_sys_clock_khz(200000, true)` ([LogicAnalyzer.c:286](../LogicAnalyzer.c#L286)) |
| Max sample rate (normal) | 100 MHz ([LogicAnalyzer_Board_Settings.h:20](../LogicAnalyzer_Board_Settings.h#L20)) |
| Max sample rate (blast) | 200 MHz ([LogicAnalyzer_Board_Settings.h:21](../LogicAnalyzer_Board_Settings.h#L21)) |
| Capture buffer | 384 KB (`128 * 3 * 1024`), statically allocated in SRAM ([LogicAnalyzer_Board_Settings.h:22](../LogicAnalyzer_Board_Settings.h#L22), [LogicAnalyzer_Capture.c:61](../LogicAnalyzer_Capture.c#L61)) |
| Channels | 24 max ([LogicAnalyzer_Board_Settings.h:23](../LogicAnalyzer_Board_Settings.h#L23)) |
| Input pin base | GPIO 2 ([LogicAnalyzer_Board_Settings.h:15](../LogicAnalyzer_Board_Settings.h#L15)) |
| Complex trigger pins | OUT=GPIO 0, IN=GPIO 1 ([LogicAnalyzer_Board_Settings.h:16-17](../LogicAnalyzer_Board_Settings.h#L16-L17)) |
| LED | GPIO 25 ([LogicAnalyzer_Board_Settings.h:14, 18](../LogicAnalyzer_Board_Settings.h#L14)) |
| Host link | USB CDC via TinyUSB (`pico_enable_stdio_usb`) ([CMakeLists.txt:70](../CMakeLists.txt#L70)) |
| Binary layout | Release builds run from SRAM (`pico_set_binary_type copy_to_ram`) ([CMakeLists.txt:51-54](../CMakeLists.txt#L51-L54)) |
| USB VID:PID | 0x1209:0x3020 ([CMakeLists.txt:87](../CMakeLists.txt#L87)) |
| Firmware version string | `"V6_0"` — hard-coded at [CMakeLists.txt:58](../CMakeLists.txt#L58) |

After the cleanup pass this tree is exactly 9 files: 3 C sources, 4 headers, 1 PIO source, plus CMakeLists + build settings + SDK import. Total C/header line count: ~1862 lines.

---

## 3. Architecture snapshot

**Main loop** — [LogicAnalyzer.c:283-409](../LogicAnalyzer.c#L283). Polls USB, dispatches to `processData()`, and in the capture-active branch polls `IsCapturing()` and transfers the buffer back over CDC when done.

**Capture** — [LogicAnalyzer_Capture.c](../LogicAnalyzer_Capture.c). Four modes:

| Mode | Trigger code | Max rate | Notes |
|---|---|---|---|
| Simple | 0 (default) | 100 MHz | Single-pin edge via PIO JMP |
| Complex | 1 | 66 MHz | Dual-SM pattern match; trigger SM runs at full speed, signals capture SM via `COMPLEX_TRIGGER_IN_PIN` |
| Fast | 2 | 100 MHz | 32-instruction PIO jump-table pattern |
| Blast | 3 | 200 MHz | No trigger; continuous until buffer full |

All four modes funnel sample DWORDs through two ping-pong DMA channels (`dmaPingPong0 → dmaPingPong1 → dmaPingPong0`) that auto-rewind on completion via `dma_handler()` ([LogicAnalyzer_Capture.c:221-240](../LogicAnalyzer_Capture.c#L221-L240)).

**Burst timing** — When `loopCount > 1` the firmware installs an NMI handler on `PIO0_IRQ_1` and a SysTick rollover handler to timestamp each loop boundary. Timestamps are stored in `loopTimestamp[256]` and returned with the capture payload ([LogicAnalyzer_Capture.c:52-54, 880-896](../LogicAnalyzer_Capture.c#L52-L54)). This is the only path that touches RP2350-specific NMI registers (`EPPB->NMI_MASK0`).

**Host protocol** — framed binary, described inline at [LogicAnalyzer.c:219-234](../LogicAnalyzer.c#L219-L234). Start `0x55 0xAA`, end `0xAA 0x55`, escape `0xF0` (XOR-decoded). Seven commands: ID, capture, (reserved 2/3 — now `ERR_UNSUPPORTED`), bootloader reset, blink on/off.

---

## 4. RP2350 capabilities: used vs. left on the table

| Capability | Used? | Notes |
|---|---|---|
| PIO block 0 | Yes | Capture + trigger SMs |
| PIO block 1 | Partially | Used only by the complex-trigger mode |
| **PIO block 2** | **No** | RP2350's third PIO is idle — available for compression, protocol framing, or parallel-stream encoding |
| DMA | 2 channels claimed | RP2350 has 16 channels available |
| **HSTX** | **No** | Dedicated high-speed TX block — could stream samples to an FPGA/bridge without CPU in the loop |
| Dual core | Core 0 only | Core 1 is idle on this build (WiFi path removed). Opportunity for post-processing, RLE, or streaming encoder |
| **Cortex-M33 security (TrustZone)** | **No** | Not configured; firmware runs entirely in non-secure or default state |
| **RISC-V target (Hazard3)** | **No** | CMake pins Arm; not exercised |
| SRAM | 384 KB of ~520 KB | ~136 KB unclaimed |
| `EPPB->NMI_MASK0` | Yes | Correctly replaces RP2040's `syscfg_hw->proc0_nmi_mask` at [LogicAnalyzer_Capture.c:395, 1162](../LogicAnalyzer_Capture.c#L395) |
| vreg overclock | Removed | Non-turbo build keeps default voltage |

---

## 5. Feature improvements (prioritized)

### Do first
1. **Run-length or delta encoding for returned samples.** Logic-analyzer traces are overwhelmingly quiet between transitions — current firmware ships raw DWORDs. A simple RLE on core 1 or PIO2 would cut USB transfer time ~3× for typical signals with no capture-side cost. Touch points: the post-capture loop at [LogicAnalyzer.c:316-357](../LogicAnalyzer.c#L316-L357), and add a new "encoded" capture mode bit to `CAPTURE_REQUEST.captureMode`.
2. **Protocol version handshake.** The ID response at [LogicAnalyzer.c:129-144](../LogicAnalyzer.c#L129-L144) is a flat string. Any struct change (e.g., adding a channel to `CAPTURE_REQUEST`) silently breaks clients. Add a `PROTO:N` line and a capability TLV; bump on any `CAPTURE_REQUEST` layout change.
3. **Boot self-test.** Flash CRC of firmware image, PIO loopback (push known pattern through DMA and verify), and a DMA scribble test. Report results via the existing string response mechanism. Cheap and catches partial-flash failures in the field.

### Do next
4. **Streaming partial-buffer transfer** for captures that don't need the whole 384 KB buffer. Today the host waits for the full capture + round-trip; streaming the completed half of the ping-pong buffer while the other half fills would halve apparent latency for long captures.
5. **External trigger in/out wired through to host.** `COMPLEX_TRIGGER_IN_PIN`/`COMPLEX_TRIGGER_OUT_PIN` are already allocated but never exposed as a standalone trigger source. Add a `triggerType = 4` (external) that captures on edge of `COMPLEX_TRIGGER_IN_PIN`, and a capability to assert `COMPLEX_TRIGGER_OUT_PIN` at trigger event for chaining multiple instruments.
6. **Progress/heartbeat events during long captures.** The current `while(capturing)` loop at [LogicAnalyzer.c:307-408](../LogicAnalyzer.c#L307-L408) is silent for up to the full buffer fill time. Even a 1 Hz "CAPTURING:<bytes_so_far>\n" would let hosts show a progress bar and detect stuck captures.

### Nice to have
7. **HSTX streaming output.** Pipe the sample stream directly to an HSTX pin group; with appropriate glue on the host (external USB3 bridge, FPGA, etc.) this bypasses USB CDC entirely and unlocks sustained multi-hundred-MHz transfer.
8. **Core 1 as a work engine.** Compression, checksum, or a second simultaneous capture (different pin group) — anything to use the idle second core.
9. **Firmware image CRC in the ID response** so the host can verify it matches the expected blob without reading back flash.

---

## 6. Reliability & robustness

Issues keyed to current-tree line numbers.

### Host protocol parsing
- **`uint8_t bufferPos` can wrap inside a 128-byte buffer** ([LogicAnalyzer.c:29-31, 88-101](../LogicAnalyzer.c#L29)). `messageBuffer[bufferPos++] = data[pos]` executes before the bounds check; at `bufferPos == 128` the write lands one past the array, and the overflow check only triggers at 256. Fix: tighten the check to `>= sizeof(messageBuffer)` *before* the write, or declare `messageBuffer[256]` to match the overflow threshold.
- **`sprintf` into a 64-byte stack buffer** ([LogicAnalyzer.c:134-143](../LogicAnalyzer.c#L134-L143)). Field widths are currently bounded by the `%d` format of small-ish ints, but the pattern invites future-me to add a longer string and find it the hard way. Use `snprintf`.
- **`CAPTURE_REQUEST*` cast of `messageBuffer + 3`** ([LogicAnalyzer.c:150](../LogicAnalyzer.c#L150)). No length check against `sizeof(CAPTURE_REQUEST)`; the framing check accepts any frame that terminates with `0xAA 0x55`, so a short frame reads into uninitialized stack memory via `req->channels[]` etc. Add a length gate: `if (bufferPos < 3 + sizeof(CAPTURE_REQUEST) + 2) reject`.
- **No checksum on the capture request.** The old flash-settings path had one; the capture path does not. Recommend a 1-byte XOR checksum over the struct, or upgrade to CRC-8.

### Cross-core / ISR hygiene
- **`capturing` is not `volatile`** ([LogicAnalyzer.c:33](../LogicAnalyzer.c#L33)). Written by the main loop, read by `processCancel()` which is called from the same loop — currently single-core so this is ok, but any future refactor that moves cancel to an interrupt or to core 1 will trip.
- **`captureFinished` / `captureProcessed` are plain `bool`** ([LogicAnalyzer_Capture.c:48-49](../LogicAnalyzer_Capture.c#L48-L49)). They're written from ISR context (DMA and PIO completion handlers) and read from the main loop. Should be `volatile`. The compiler is free to hoist the read.
- **`timestampIndex` is `volatile uint8_t` with no bounds guard** ([LogicAnalyzer_Capture.c:53, 896](../LogicAnalyzer_Capture.c#L53)). The NMI handler writes `loopTimestamp[timestampIndex++]`; if loopCount > 256 the index wraps and overwrites earlier entries silently. The array is 256 slots; enforce the limit at request time (`req->loopCount <= 255`) or saturate in the ISR.

### Resource management
- **`dma_claim_unused_channel(true)` aborts the firmware on exhaustion** ([LogicAnalyzer_Capture.c:433, 481-482](../LogicAnalyzer_Capture.c#L433)). A malformed request that fails mid-setup can leak channels; subsequent requests then hit the assert. Pass `false` and handle the `-1` return as `CAPTURE_ERROR`.
- **`irq_remove_handler` / `pio_remove_program` / `pio_sm_unclaim` return codes are all ignored** (16+ call sites in `LogicAnalyzer_Capture.c`). Failures here leave orphaned resources. At minimum, log and refuse the next capture until teardown succeeds.
- **DMA handler resets both channels unconditionally** ([LogicAnalyzer_Capture.c:221-240](../LogicAnalyzer_Capture.c#L221-L240)). The if/else is structurally exclusive, but if a spurious IRQ ever fires with both `get_irq0_status` bits clear, the else-branch still acknowledges and rewinds channel 1. Add an explicit "neither claimed" guard.

### Arithmetic / TODO-marked
- **`//TODO: CHECK` on the transferred-sample calculation** at [LogicAnalyzer_Capture.c:198](../LogicAnalyzer_Capture.c#L198): `uint32_t transfer = (transferCount - transferPos) - 1;`. This drives the returned sample count. An off-by-one here corrupts every capture's length; the reader trusts this value.
- **`//TODO: CHECK` on `lastTail = lastPostSize`** at [LogicAnalyzer_Capture.c:359](../LogicAnalyzer_Capture.c#L359) in the blast completion path. Governs where blast captures end in the ring.
- **`//TODO: HERE` marker** at [LogicAnalyzer_Capture.c:414](../LogicAnalyzer_Capture.c#L414), immediately above `configureBlastDMA`. Context-free marker; needs investigation.
- **`transferPos` sentinel `0xFFFFFFFF` stored in a signed `int32_t`** ([LogicAnalyzer_Capture.c:181-194](../LogicAnalyzer_Capture.c#L181-L194)). The comparison works because the compiler accepts the implicit conversion, but the sentinel reads as `-1` when the variable is inspected with a debugger. Make it `uint32_t` and compare accordingly.

---

## 7. Security

Threat model is narrow — this device is attached over USB to a trusted PC — but the parser still accepts untrusted bytes. Concerns:

- **No authentication on the `reset_usb_boot` command** ([LogicAnalyzer.c:182-185](../LogicAnalyzer.c#L182)). Anything that can frame an `0x55 0xAA 04 … 0xAA 0x55` sequence over CDC puts the device in BOOTSEL. Acceptable in a trusted-host model but worth documenting.
- **No transport integrity.** USB CDC is reliable at the USB layer, but the application frame has no CRC/HMAC; a flipped bit in the escape-decoding path silently produces a different `CAPTURE_REQUEST`.
- **Host supplies frequency, sample counts, channel lists directly into hardware registers.** An attacker who can write to the CDC device can drive the RP2350 to its clock limits; non-turbo keeps vreg default so thermals stay tame, but a `frequency = 0` or huge `preSamples` value should be validated before use.

No OTA path exists — firmware update is only via RP2350 UF2 bootloader — so there is no supply-chain concern in the firmware itself.

---

## 8. Build & toolchain observations

- **No warning flags enabled.** `CMakeLists.txt` never sets `-Wall -Wextra -Werror`. Adding them is cheap and will flag several of the issues above (notably ignored return values and implicit signed/unsigned).
- **No stack protector / no LTO.** `-fstack-protector-strong` costs essentially nothing at 200 MHz; LTO would shrink the RAM-resident image.
- **No tests.** Zero unit tests, zero host-side protocol tests. The protocol parser is ~80 lines of escape/framing logic that would be straightforward to fuzz off-target.
- **No static analysis.** `clang-tidy` or `cppcheck` would catch the `volatile` omissions and unchecked returns.
- **Firmware version string is hard-coded** at [CMakeLists.txt:58](../CMakeLists.txt#L58) (`V6_0`). Auto-derive from git describe.
- **`pico_add_extra_outputs`** is correctly used at [CMakeLists.txt:80](../CMakeLists.txt#L80) — UF2 drops out automatically.

---

## 9. Prioritized recommendations

### Do first (all are <1 hour each, measurable risk reduction)
1. Tighten the protocol-parser bounds check: move it before the write, grow `messageBuffer` to 256, and add a length gate on the `CAPTURE_REQUEST` cast. ([LogicAnalyzer.c:88-150](../LogicAnalyzer.c#L88))
2. Mark `captureFinished`, `captureProcessed`, `capturing` as `volatile`. ([LogicAnalyzer.c:33](../LogicAnalyzer.c#L33), [LogicAnalyzer_Capture.c:48-49](../LogicAnalyzer_Capture.c#L48-L49))
3. Resolve the three `//TODO: CHECK` / `//TODO: HERE` markers in `LogicAnalyzer_Capture.c` by writing a capture with a known-length pattern and comparing the returned length/first-sample values byte-for-byte.

### Do next
4. Add `-Wall -Wextra` to `target_compile_options`, triage the warnings, then raise to `-Werror`.
5. Stop letting `dma_claim_unused_channel(true)` abort the firmware; return a clean `CAPTURE_ERROR` on allocation failure.
6. Ship a protocol version field and a capability TLV in the ID response, then document the wire format in this `docs/` folder.

### Nice to have
7. RLE or delta compression on sample return (core 1 or PIO2).
8. Streaming partial-buffer transfer during capture.
9. Boot self-test (CRC + PIO/DMA loopback).

---

## 10. Verification

After any change from the "Do first" list, run through this checklist:

1. **Build.** `cmake -B build -G Ninja` then `ninja -C build`. Expect `LogicAnalyzer.uf2` to produce with no warnings once `-Wall -Wextra` is enabled.
2. **Flash** the UF2 onto a Pico 2 and confirm `LOGIC_ANALYZER_PICO_2_V6_0` comes back on the ID command.
3. **Exercise each capture mode** from the host software:
   - Simple edge trigger (rising and falling) on one channel.
   - Complex pattern trigger on 2+ channels.
   - Fast trigger on a 5-bit pattern.
   - Blast mode at 200 MHz with no trigger.
4. **Fault injection** — malformed frames:
   - Frame shorter than `CAPTURE_REQUEST`.
   - Frame with `0xF0 0xF0` (double-escape collision).
   - 129-byte payload (hits old overflow boundary).
   - Disconnect USB during capture; confirm device recovers and accepts next capture.
5. **Burst-timing regression** — request a capture with `loopCount = 10` and verify the timestamp array comes back with 10 monotonically increasing entries.
6. **Cancel path** — start a capture, send any byte, confirm `StopCapture()` fires and the device accepts a fresh capture request within 2 seconds.

---

## Appendix: surviving file layout

```
Firmware/LogicAnalyzer_V2/
├── CMakeLists.txt
├── LogicAnalyzer.c                    (414 lines — main, USB, protocol)
├── LogicAnalyzer.pio                  (PIO programs: blast / positive / negative / measurebursts)
├── LogicAnalyzer_Board_Settings.h     (25 lines — all hardware config)
├── LogicAnalyzer_Build_Settings.cmake (board pin; non-turbo)
├── LogicAnalyzer_Capture.c            (1354 lines — PIO/DMA, 4 capture modes, NMI timestamps)
├── LogicAnalyzer_Capture.h            (26 lines)
├── LogicAnalyzer_Structs.h            (43 lines — CAPTURE_REQUEST only)
├── pico_sdk_import.cmake
└── docs/
    └── audit_opus.md                  (this file)
```

Everything unrelated to Pico 2 non-turbo (WiFi core, ws2812 LED, shared buffers, event machine, lwIP config, multi-board publish script) was removed in the same pass that produced this audit.
