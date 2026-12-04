#include "lib/resource_slots.hpp"

#include <array>
#include <cstdint>
#include <type_traits>

#include "test_support.hpp"

namespace {

struct SlotTag {};
struct OtherTag {};

using Slots = tinyos::ResourceSlots<int, SlotTag, 4>;
using Id = Slots::Id;
using Status = Slots::Status;

static_assert(!std::is_copy_constructible_v<Slots>);
static_assert(!std::is_move_constructible_v<Slots>);
static_assert(!std::is_assignable_v<
              tinyos::ResourceId<SlotTag>&, tinyos::ResourceId<OtherTag>>);

void require_same_id(Id actual, Id expected, const char* message) {
    tinyos_test::require_equal(actual.index, expected.index, message);
    tinyos_test::require_equal(actual.generation, expected.generation, message);
}

void test_acquire_release_and_reuse() {
    Slots slots{};

    Id first{};
    tinyos_test::require_equal(slots.acquire(first), Status::Ok,
                               "the first acquire must succeed");
    int* first_address = slots.get(first);
    tinyos_test::require(first_address != nullptr, "a fresh handle must resolve");
    *first_address = 11;

    tinyos_test::require_equal(slots.release(first), Status::Ok,
                               "the first release must succeed");
    tinyos_test::require(slots.get(first) == nullptr,
                         "a released handle must not resolve");
    tinyos_test::require_equal(slots.release(first), Status::AlreadyReleased,
                               "a second release of the same handle must be rejected");

    Id second{};
    tinyos_test::require_equal(slots.acquire(second), Status::Ok,
                               "the released slot must be reusable");
    tinyos_test::require_equal(second.index, first.index,
                               "the released slot number must be reused");
    tinyos_test::require(second.generation != first.generation,
                         "a reused slot must receive a new generation");
    tinyos_test::require(slots.get(first) == nullptr,
                         "an old-generation handle must not resolve");
    tinyos_test::require(slots.get(second) != nullptr,
                         "the new-generation handle must resolve");
    tinyos_test::require(slots.get(second) == first_address,
                         "the slot address must remain stable across reuse");

    tinyos_test::require_equal(slots.release(first), Status::StaleHandle,
                               "releasing an old handle after reuse must be stale");
    tinyos_test::require_equal(slots.release(second), Status::Ok,
                               "the current handle must still release cleanly");
}

void test_full_slot_preserves_output() {
    Slots slots{};
    std::array<Id, 4> ids{};

    for (Id& id : ids) {
        tinyos_test::require_equal(slots.acquire(id), Status::Ok,
                                   "all four slots must be acquirable");
    }

    Id unchanged{17, 23};
    tinyos_test::require_equal(slots.acquire(unchanged), Status::NoSpace,
                               "a full table must reject acquire");
    require_same_id(unchanged, Id{17, 23},
                    "a failed acquire must preserve the output handle");

    for (const Id id : ids) {
        tinyos_test::require_equal(slots.release(id), Status::Ok,
                                   "every slot must release");
    }
}

void test_invalid_and_stale_release() {
    Slots slots{};

    Id invalid{4, 0};
    tinyos_test::require_equal(slots.release(invalid), Status::InvalidHandle,
                               "an out-of-range release must be rejected");
    tinyos_test::require(slots.get(invalid) == nullptr,
                         "an out-of-range handle must not resolve");

    Id current{};
    tinyos_test::require_equal(slots.acquire(current), Status::Ok,
                               "acquire a slot for stale-generation testing");
    Id stale = current;
    ++stale.generation;
    tinyos_test::require_equal(slots.release(stale), Status::StaleHandle,
                               "a mismatched generation must be rejected");
    tinyos_test::require(slots.get(current) != nullptr,
                         "a rejected stale release must not release the current slot");
    tinyos_test::require_equal(slots.release(current), Status::Ok,
                               "the valid handle must still release after a stale attempt");
}

void test_reuse_after_individual_release() {
    Slots slots{};
    std::array<Id, 4> ids{};

    for (Id& id : ids) {
        tinyos_test::require_equal(slots.acquire(id), Status::Ok,
                                   "fill the table before selective reuse");
    }

    const Id released = ids[2];
    tinyos_test::require_equal(slots.release(released), Status::Ok,
                               "release one interior slot");
    Id replacement{};
    tinyos_test::require_equal(slots.acquire(replacement), Status::Ok,
                               "reuse the released interior slot");
    tinyos_test::require_equal(replacement.index, released.index,
                               "reuse must select the released slot");
    tinyos_test::require_equal(slots.get(released), nullptr,
                               "the old handle must remain stale after replacement");
    tinyos_test::require(slots.get(replacement) != nullptr,
                         "the replacement handle must resolve");
}

} // namespace

int test_resource_slots() {
    bool passed = true;
    passed = tinyos_test::run_case(
                 "resource slots: acquire, release, reuse and stale handles",
                 test_acquire_release_and_reuse) && passed;
    passed = tinyos_test::run_case(
                 "resource slots: full capacity preserves output",
                 test_full_slot_preserves_output) && passed;
    passed = tinyos_test::run_case(
                 "resource slots: invalid and stale releases do not mutate occupancy",
                 test_invalid_and_stale_release) && passed;
    passed = tinyos_test::run_case(
                 "resource slots: selective release reuses the same stable slot",
                 test_reuse_after_individual_release) && passed;
    return passed ? 0 : -1;
}
