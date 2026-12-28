#include <unity.h>

#include <boost/sml.hpp>
#include <cstring>
#include <string>

#include "utils/typeName.h"

void setUp() {}
void tearDown() {}

namespace {
struct Offered {};
template <class T>
struct Queue {
    struct Entry {};
};
auto atNamespaceScope = []() { return true; };

template <class T>
std::string named() {
    constexpr TypeName name = typeName<T>();
    return std::string(name.text, name.length);
}

// The log reads as it did with Boost.SML's names.
template <class T>
void reads_as_before() {
    TEST_ASSERT_EQUAL_STRING(boost::sml::aux::get_type_name<T>(), named<T>().c_str());
}
}  // namespace

void a_name_is_the_type_alone() {
    TEST_ASSERT_EQUAL_STRING("int", named<int>().c_str());
    static_assert(typeName<int>().length == 3, "known when the firmware is built");
}

void names_read_as_before() {
    reads_as_before<int>();
    reads_as_before<Offered>();
    reads_as_before<Queue<int[3]>::Entry>();
    reads_as_before<const Queue<Offered>&>();
    reads_as_before<decltype(atNamespaceScope)>();
    const auto inFunction = [](const Offered&) { return false; };
    reads_as_before<decltype(inFunction)>();
    reads_as_before<boost::sml::back::initial>();
}

void a_name_points_into_the_compilers_own_text() {
    const TypeName whole = typeText<Offered>();
    const TypeName name = typeName<Offered>();
    TEST_ASSERT_TRUE(name.text > whole.text);
    TEST_ASSERT_TRUE(name.text + name.length < whole.text + whole.length);
}

int main() {
    UNITY_BEGIN();
    RUN_TEST(a_name_is_the_type_alone);
    RUN_TEST(names_read_as_before);
    RUN_TEST(a_name_points_into_the_compilers_own_text);
    return UNITY_END();
}
