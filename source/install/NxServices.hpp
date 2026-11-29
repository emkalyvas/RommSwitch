#pragma once

#include <switch.h>

// System calls a title installer needs that libnx doesn't wrap. Command ids are the ones
// documented on switchbrew.org and used by the open-source installers (Awoo, Tinleaf,
// Goldleaf).

// An application's content meta on a storage, as ns keeps it in the application record.
typedef struct {
    NcmContentMetaKey key;
    u8 storage_id;
    u8 padding[7];
} NsxContentStorageRecord;

// es: ImportTicket (cmd 1).
Result esxInitialize(void);
void esxExit(void);
Result esxImportTicket(const void* ticket, size_t ticketSize, const void* cert, size_t certSize);

// ns IApplicationManagerInterface; call after nsInitialize().
Result nsxPushApplicationRecord(u64 applicationId, u8 lastModifiedEvent, const NsxContentStorageRecord* records,
                                size_t count);  // cmd 16
Result nsxListApplicationRecordContentMeta(u64 offset, u64 applicationId, NsxContentStorageRecord* out, size_t count,
                                           s32* outRead);  // cmd 17
Result nsxDeleteApplicationRecord(u64 applicationId);       // cmd 27
