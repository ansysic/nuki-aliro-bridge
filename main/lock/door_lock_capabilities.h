/*
   This example code is in the Public Domain (or CC0 licensed, at your option.)

   Unless required by applicable law or agreed to in writing, this
   software is distributed on an "AS IS" BASIS, WITHOUT WARRANTIES OR
   CONDITIONS OF ANY KIND, either express or implied.
*/

#pragma once

#include <stdint.h>

namespace DoorLockCapabilities {

// Maximum number of user records that the lock can store.
constexpr uint16_t kUsers = 10;
static_assert(kUsers < 0xfffe, "Reserve the all-users sentinel and avoid index wraparound");
// Maximum number of credential references associated with one user:
// one PIN, one issuer key and three endpoint keys (iPhone, Watch, spare).
constexpr uint8_t kCredentialsPerUser = 5;
// Total number of PIN credential slots, shared by all users.
constexpr uint16_t kPinCredentialSlots = 10;

// Total number of Aliro credential issuer key slots.
constexpr uint16_t kAliroCredentialIssuerKeySlots = 4;
// Total occupied capacity shared across Aliro evictable and non-evictable
// endpoint keys. Each endpoint-key type has this index range, but Matter
// enforces the limit against their combined occupied count.
constexpr uint16_t kAliroEndpointKeySlots = 10;

// Maximum index range among credential types, not a reserved RAM stride.
// Persistent records are read into bounded working buffers on demand.
constexpr uint16_t kCredentialSlotsPerType = kPinCredentialSlots;
static_assert(kCredentialSlotsPerType >= kPinCredentialSlots);
static_assert(kCredentialSlotsPerType >= kAliroCredentialIssuerKeySlots);
static_assert(kCredentialSlotsPerType >= kAliroEndpointKeySlots);

} // namespace DoorLockCapabilities
