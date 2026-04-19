# GusmanLogicAnalyzer Firmware (LogicAnalyzer_V2) Audit Report

## 1. Overview
The **LogicAnalyzer_V2** (GPro) is a high-speed logic analyzer firmware designed for the RP2350 (Pico 2). It leverages the RP2350's PIO and DMA subsystems to achieve sampling speeds up to 200Msps in Blast mode and 100Msps in standard modes.

## 2. Architectural Insights
*   **Multi-Stage Triggering:** The system implements various triggering methods:
    *   **Simple:** Edge-based triggering.
    *   **Complex:** Pattern-based triggering using pin feedback.
    *   **Fast:** Jump-table-based triggering for high-speed conditions.
*   **DMA Ping-Pong:** It uses dual DMA channels to maintain a circular capture buffer. This mechanism enables seamless pre-trigger and post-trigger data collection.
*   **In-Place Processing:** To optimize memory usage, the firmware reorders bit-packed capture data in-place within the main capture buffer before transmitting it over USB.

## 3. Identified Issues & Potential Bugs
*   **Buffer Overflow Risk in `processData`:** The `messageBuffer` is defined with a length of 128 bytes, but the bounds check evaluates `if(bufferPos >= 256)`. Since `bufferPos` might be a `uint8_t`, this condition is impossible to meet, and out-of-bounds writes (e.g., at index 128) can occur. This flaw could lead to memory corruption during long or malformed USB packets.
*   **High CPU Usage in `GetBuffer`:** The bit-shuffling logic is `O(N)` and relies on numerous bitwise operations. This computationally heavy in-place reordering may cause significant delays in data transmission.
*   **24-Channel Pin Mapping Limitation:** Although the hardware is designed to support 24 channels, the PIO programs sometimes shift 29 or 32 bits. The mapping involves non-contiguous GPIOs, which might complicate logic or introduce unnecessary overhead.

## 4. Recommendations & Advice
*   **Fix Bounds Checking:** Immediately correct the `messageBuffer` bounds check in `processData` to `if(bufferPos >= 128)` (or the actual buffer size) to prevent memory corruption.
*   **Optimize Data Packing:** Profile the bit-reordering loop. Consider using SIMD-like instructions available on the ARM Cortex-M33 (RP2350) or restructuring the DMA/PIO flow to write data in a more transmission-friendly format, eliminating the need for heavy in-place shuffling.
*   **Leverage Dual-Core Architecture:** The RP2350 has two cores. Consider offloading USB communication and message processing to Core 1, dedicating Core 0 entirely to managing the PIO, DMA, and real-time capture logic.
