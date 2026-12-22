#ifndef LOCKBOX_BOARD_H
#define LOCKBOX_BOARD_H

void initPinConfig();
void initMotorGPIO();
void initPowerDetect();
void initServices();
void initButtonGPIO();

// The Wi-Fi network a phone wrote to the legacy Bluetooth characteristic
// during first setup goes to the state machine. Called from the delay task.
void serviceLegacyBle();

void initBoard();

#endif  // LOCKBOX_BOARD_H
