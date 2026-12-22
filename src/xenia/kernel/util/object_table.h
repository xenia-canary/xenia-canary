/**
 ******************************************************************************
 * Xenia : Xbox 360 Emulator Research Project                                 *
 ******************************************************************************
 * Copyright 2020 Ben Vanik. All rights reserved.                             *
 * Released under the BSD license - see LICENSE in the root for more details. *
 ******************************************************************************
 */

#ifndef XENIA_KERNEL_UTIL_OBJECT_TABLE_H_
#define XENIA_KERNEL_UTIL_OBJECT_TABLE_H_

#include <string>
#include <unordered_map>
#include <vector>

#include "xenia/base/mutex.h"
#include "xenia/base/string_key.h"
#include "xenia/kernel/xobject.h"
#include "xenia/xbox.h"

namespace xe {
class ByteStream;
}  // namespace xe

namespace xe {
namespace kernel {
namespace util {

class ObjectTable {
 public:
  ObjectTable();
  ~ObjectTable();

  void Reset();

  X_STATUS AddHandle(XObject* object, X_HANDLE* out_handle);
  X_STATUS DuplicateHandle(X_HANDLE orig, X_HANDLE* out_handle);
  // Optionally capture the slot generation for a later checked release.
  X_STATUS RetainHandle(X_HANDLE handle, uint64_t* out_generation = nullptr);
  X_STATUS ReleaseHandle(X_HANDLE handle);
  X_STATUS ReleaseHandleInLock(X_HANDLE handle);
  X_STATUS RemoveHandle(X_HANDLE handle);
  // Writes the object's handles, and the references held on them, into its
  // object header
  void UpdateNativeCountsInLock(XObject* object);

  // Track guest opens separately from pointer references held on the slot.
  // The optional generation rejects a slot recycled during a close callback.
  X_STATUS OpenGuestHandle(X_HANDLE handle, const XObject* object,
                           bool track_guest_opens = true,
                           uint64_t expected_generation = 0);
  // Claim an open before running guest code; report the prior total. Untracked
  // and legacy slots report -1 and must be released without a guest callback.
  X_STATUS ClaimGuestClose(X_HANDLE handle, const XObject* object,
                           int32_t* out_handle_count, uint64_t* out_generation);
  // The generation prevents a close callback from releasing a recycled slot.
  X_STATUS ReleaseHandleOf(X_HANDLE handle, const XObject* object,
                           uint64_t generation);

  bool Save(ByteStream* stream);
  bool Restore(ByteStream* stream);

  // Restores a XObject reference with a handle. Mainly for internal use - do
  // not use.
  X_STATUS RestoreHandle(X_HANDLE handle, XObject* object);
  template <typename T>
  object_ref<T> LookupObject(X_HANDLE handle, bool already_locked = false) {
    auto object = LookupObject(handle, already_locked);
    if (object) {
      if (object->type() != T::kObjectType) {
        object->Release();
        return object_ref<T>();
      }
    }
    auto result = object_ref<T>(reinterpret_cast<T*>(object));
    return result;
  }

  X_STATUS AddNameMapping(const std::string_view name, X_HANDLE handle);
  void RemoveNameMapping(const std::string_view name);
  X_STATUS GetObjectByName(const std::string_view name, X_HANDLE* out_handle);
  template <typename T>
  std::vector<object_ref<T>> GetObjectsByType(XObject::Type type) {
    std::vector<object_ref<T>> results;
    GetObjectsByType(
        type, reinterpret_cast<std::vector<object_ref<XObject>>*>(&results));
    return results;
  }

  template <typename T>
  std::vector<object_ref<T>> GetObjectsByType() {
    std::vector<object_ref<T>> results;
    GetObjectsByType(
        T::kObjectType,
        reinterpret_cast<std::vector<object_ref<XObject>>*>(&results));
    return results;
  }

  std::vector<object_ref<XObject>> GetAllObjects();
  void PurgeAllObjects();  // Purges the object table of all guest objects

 private:
  friend class xe::kernel::XObject;

  static constexpr int32_t kUntrackedGuestOpens = -1;
  static constexpr int32_t kUnknownGuestOpens = -2;
  struct ObjectTableEntry {
    int handle_ref_count = 0;
    // Unknown legacy counts stay unknown across opens, duplicates and saves.
    int32_t guest_open_count = kUntrackedGuestOpens;
    uint64_t generation = 0;
    XObject* object = nullptr;
  };
  ObjectTableEntry* LookupTableInLock(X_HANDLE handle);
  ObjectTableEntry* LookupTable(X_HANDLE handle);
  XObject* LookupObject(X_HANDLE handle, bool already_locked);
  // For native-pointer resolution only, with the global lock held. Closed
  // handles may still own pointer references to the object at this address.
  XObject* LookupNativeObject(X_HANDLE handle, uint32_t guest_object);
  void GetObjectsByType(XObject::Type type,
                        std::vector<object_ref<XObject>>* results);

  X_HANDLE TranslateHandle(X_HANDLE handle);
  static constexpr uint32_t GetHandleSlot(X_HANDLE handle, bool host) {
    handle &= host ? ~XObject::kHandleHostBase : ~XObject::kHandleBase;
    return handle >> 2;
  }
  X_STATUS FindFreeSlot(uint32_t* out_slot, bool host);
  bool Resize(uint32_t new_capacity, bool host);

  xe::global_critical_region global_critical_region_;
  uint32_t table_capacity_ = 0;
  uint32_t host_table_capacity_ = 0;
  ObjectTableEntry* table_ = nullptr;
  ObjectTableEntry* host_table_ = nullptr;
  uint32_t last_free_entry_ = 0;
  uint32_t last_free_host_entry_ = 0;
  uint64_t next_handle_generation_ = 0;
  std::unordered_map<string_key_insensitive, X_HANDLE> name_table_;
};

// Generic lookup
template <>
object_ref<XObject> ObjectTable::LookupObject<XObject>(X_HANDLE handle,
                                                       bool already_locked);

}  // namespace util
}  // namespace kernel
}  // namespace xe

#endif  // XENIA_KERNEL_UTIL_OBJECT_TABLE_H_
