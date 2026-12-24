#pragma once
#include <bolt_lock_manager.h>
#include <esp_err.h>

// A phone is at the reader, its key is not verified yet.
void app_phone_detected();

// Shows the state with the LED and opens the door for a verified Wallet key.
esp_err_t app_driver_set_lock_state(BoltLockManager::State state, BoltLockManager::OperationSource source);
