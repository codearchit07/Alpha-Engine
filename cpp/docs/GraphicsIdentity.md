# Graphics instance identity and cross-instance handle validation

## Model
A handle is 64 bits: `[index:24 | generation:20 | instance:20]`. Every graphics instance has an `InstanceId` (1..1,048,575) written into
each handle it mints and checked on every use (`HandleCheck::WrongInstance`). A handle of another instance is rejected,
never touches a resource, and is counted on the rejecting instance (`crossInstanceRejects`, `invariantViolations`). A stale handle
of the same instance (destroyed resource, slot reused) is `Stale`, counted separately (`rejectedHandles`).

## What guarantees distinctness
`InstanceIdAllocator` is owned by the host (there is no process-wide allocator). Ids from ONE allocator are distinct and are
never reused while the allocator lives, so:
* instances sharing an allocator reject each other's handles, including handles of destroyed instances;
* a handle of a destroyed instance can never alias a newer instance of the same allocator.

## The limitation (formally documented, pinned by tests)
Two allocators may issue the same id. This happens with two default allocators (both start at 1), with overlapping
`InstanceIdAllocator(first, last)` ranges, and with a replacement allocator created while old handles are still in use. Then a handle
of one instance whose slot and generation happen to match a live resource of the other instance is ACCEPTED and addresses that
resource. The module cannot detect this without a global registry, which the architecture forbids (no process-global mutable state).
`test_stage47_identity.cpp::testDocumentedLimitation` asserts exactly this behaviour so it can only change deliberately.

## Rules for hosts
1. Use ONE `InstanceIdAllocator` for all graphics instances of a process (or of cooperating subsystems), created before the first
   instance and destroyed after the last instance and after the last handle is dropped.
2. If independent subsystems must not share an allocator, give each a disjoint range: `InstanceIdAllocator(first, last)`
   (e.g. 1..1000 and 1001..2000). Disjoint ranges restore full cross-instance detection (tested).
3. Never keep handles across the lifetime of their allocator.
`InstanceIdAllocator::owns(id)` lets a host assert that an id belongs to its partition.

## Hardening done in 4.7
* `Handle::make` masks every field: an out-of-range generation or instance can no longer spill into a neighbouring field and forge a
  different handle.
* A `GraphicsExtension` constructed directly with id 0 or an id above 1,048,575 is born Closed (`GraphicsStats::invalidInstanceId`):
  every operation is rejected like after shutdown, no handle is minted, the backend is never touched. The factory never passes
  such ids (an exhausted allocator returns null).
* `InstanceIdAllocator(first, last)` with an invalid range (first == 0, first > last, last above the maximum) issues nothing.
