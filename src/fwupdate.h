#pragma once
// Firmware update from the SD card, at power-up only. If the root of the card
// holds voltmeter_v*.bin, the user is asked. The image goes to the inactive OTA
// slot and is booted only after verification, so a bad file or an interrupted
// write leaves the running firmware as it is.

namespace FwUpdate {

// Returns when there is nothing to do, on SKIP, after 30 s without an answer and
// after a failure. Restarts the board after an update.
void run();

}  // namespace FwUpdate
