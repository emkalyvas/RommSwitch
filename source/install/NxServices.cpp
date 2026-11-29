#include "install/NxServices.hpp"

#include <atomic>

namespace {
Service g_es;
std::atomic<int> g_esRefs{0};
}  // namespace

Result esxInitialize(void) {
    if (g_esRefs++ > 0) return 0;
    Result rc = smGetService(&g_es, "es");
    if (R_FAILED(rc)) g_esRefs = 0;
    return rc;
}

void esxExit(void) {
    if (--g_esRefs == 0) serviceClose(&g_es);
}

Result esxImportTicket(const void* ticket, size_t ticketSize, const void* cert, size_t certSize) {
    return serviceDispatch(&g_es, 1,
                           .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In,
                                            SfBufferAttr_HipcMapAlias | SfBufferAttr_In},
                           .buffers = {{ticket, ticketSize}, {cert, certSize}}, );
}

Result nsxPushApplicationRecord(u64 applicationId, u8 lastModifiedEvent, const NsxContentStorageRecord* records,
                                size_t count) {
    const struct {
        u8 last_modified_event;
        u8 padding[7];
        u64 application_id;
    } in = {lastModifiedEvent, {0}, applicationId};
    return serviceDispatchIn(nsGetServiceSession_ApplicationManagerInterface(), 16, in,
                             .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_In},
                             .buffers = {{records, count * sizeof(NsxContentStorageRecord)}}, );
}

Result nsxListApplicationRecordContentMeta(u64 offset, u64 applicationId, NsxContentStorageRecord* out, size_t count,
                                           s32* outRead) {
    const struct {
        u64 offset;
        u64 application_id;
    } in = {offset, applicationId};
    s32 read = 0;
    Result rc = serviceDispatchInOut(nsGetServiceSession_ApplicationManagerInterface(), 17, in, read,
                                     .buffer_attrs = {SfBufferAttr_HipcMapAlias | SfBufferAttr_Out},
                                     .buffers = {{out, count * sizeof(NsxContentStorageRecord)}}, );
    if (R_SUCCEEDED(rc) && outRead) *outRead = read;
    return rc;
}

Result nsxDeleteApplicationRecord(u64 applicationId) {
    return serviceDispatchIn(nsGetServiceSession_ApplicationManagerInterface(), 27, applicationId);
}
