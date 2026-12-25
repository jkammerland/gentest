#include "cases.hpp"

#include "gentest/assertions.h"
#include "public/mock_strict_warnings_mocks.hpp"

namespace fixture {

void deprecated_methods() {
    gentest::mock<FileStore> mock_store;
    EXPECT_CALL(mock_store, write).times(1).returns(10);
    FileStore &store = mock_store;
    gentest::expect_eq(store.write(1), 10, "override of a deprecated method");

    gentest::mock<Journal> mock_journal;
    EXPECT_CALL(mock_journal, put).times(1).returns(20);
    Journal &journal = mock_journal;
    gentest::expect_eq(journal.put(1), 20, "method next to a deprecated one");

    gentest::mock<Device> mock_device;
    EXPECT_CALL(mock_device, id).times(1).returns(30);
    EXPECT_CALL(mock_device, reset).times(1).returns(31);
    Device &device = mock_device;
    gentest::expect_eq(device.id(), 30, "override of a method of a deprecated class");
    gentest::expect_eq(device.reset(), 31, "method inherited from a deprecated class");
}

void unavailable_methods() {
    gentest::mock<Disk> mock_disk;
    EXPECT_CALL(mock_disk, format).times(1).returns(40);
    EXPECT_CALL(mock_disk, copy<int>).times(1).returns(41);
    Disk &disk = mock_disk;
    gentest::expect_eq(disk.format(1), 40, "override of an unavailable method");
    gentest::expect_eq(mock_disk.copy(1), 41, "member template next to an unavailable final method");
}

void non_virtual_destructor() {
    gentest::mock<Subscription> mock_subscription;
    EXPECT_CALL(mock_subscription, notify).times(1);
    EXPECT_CALL(mock_subscription, filter).times(1).returns(50);
    Subscription &subscription = mock_subscription;
    subscription.notify(1);
    subscription.Subscription::notify(2);
    gentest::expect_eq(subscription.last, 50, "protected method of a class without a virtual destructor");
}

} // namespace fixture
