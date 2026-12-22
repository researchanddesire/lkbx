#include <unity.h>

#include <initializer_list>

#include "../../src/utils/tlsGroupOrder.h"

void setUp() {}
void tearDown() {}

namespace {
enum Group { NONE, P256, P384, P521, X25519 };

template <size_t Size>
void expect(std::initializer_list<Group> wanted, const Group (&got)[Size]) {
    size_t i = 0;
    for (const Group group : wanted) TEST_ASSERT_EQUAL(group, got[i++]);
    TEST_ASSERT_EQUAL(NONE, got[i]);
}
}  // namespace

void test_the_wanted_group_comes_first_and_the_others_keep_their_order() {
    const Group list[] = {P521, P384, P256, X25519, NONE};
    Group out[5];
    TEST_ASSERT_TRUE(tlsGroups::preferFirst(list, P256, NONE, out));
    expect({P256, P521, P384, X25519}, out);
}

void test_a_list_that_starts_with_it_stays_as_it_is() {
    const Group list[] = {P256, P521, NONE};
    Group out[5];
    TEST_ASSERT_TRUE(tlsGroups::preferFirst(list, P256, NONE, out));
    expect({P256, P521}, out);
}

void test_a_list_without_it_stays_as_it_is() {
    const Group list[] = {P521, P384, NONE};
    Group out[5];
    TEST_ASSERT_TRUE(tlsGroups::preferFirst(list, P256, NONE, out));
    expect({P521, P384}, out);
}

void test_an_empty_list_stays_empty() {
    const Group list[] = {NONE};
    Group out[1];
    TEST_ASSERT_TRUE(tlsGroups::preferFirst(list, P256, NONE, out));
    expect({}, out);
}

void test_a_list_that_does_not_fit_is_refused() {
    const Group list[] = {P521, P384, P256, NONE};
    Group exact[4];
    TEST_ASSERT_TRUE(tlsGroups::preferFirst(list, P256, NONE, exact));
    Group small[3];
    TEST_ASSERT_FALSE(tlsGroups::preferFirst(list, P256, NONE, small));
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(test_the_wanted_group_comes_first_and_the_others_keep_their_order);
    RUN_TEST(test_a_list_that_starts_with_it_stays_as_it_is);
    RUN_TEST(test_a_list_without_it_stays_as_it_is);
    RUN_TEST(test_an_empty_list_stays_empty);
    RUN_TEST(test_a_list_that_does_not_fit_is_refused);
    return UNITY_END();
}
