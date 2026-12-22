#ifndef LOCKBOX_TLS_GROUP_ORDER_H
#define LOCKBOX_TLS_GROUP_ORDER_H

#include <cstddef>
#include <initializer_list>

// Which key exchange group the box asks for first when it sets up a secure
// connection (services/tlsGroups.cpp).
namespace tlsGroups {

// Copies `list`, which ends with `end`, into `out` with `first` moved to the
// front and every other group in the order it had. A list without `first` is
// copied as it is. Returns false when the list does not fit.
template <typename Group, size_t Size>
bool preferFirst(const Group *list, Group first, Group end,
                 Group (&out)[Size]) {
    size_t count = 0;
    for (const bool wanted : {true, false}) {
        for (const Group *group = list; *group != end; ++group) {
            if ((*group == first) != wanted) continue;
            if (count + 1 >= Size) return false;
            out[count++] = *group;
        }
    }
    out[count] = end;
    return true;
}

}  // namespace tlsGroups

#endif  // LOCKBOX_TLS_GROUP_ORDER_H
