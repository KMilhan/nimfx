#!/bin/sh
# Fails if a library exports anything that is missing in its list, or the other way
# round. "make check" runs it next to the library: check-symbols.sh LIBRARY.symbols
# To change the public API on purpose, change the list too. It is sorted in the C
# locale.
list=$1
library=.libs/$(basename "$list" .symbols).so

if [ ! -e "$library" ]; then
    echo "There is no shared library $library"
    exit 77
fi

# Names that start with "_" belong to the toolchain. Only builds for tests/profile
# have nimfx_profile_*.
nm -D --defined-only "$library" | awk '{ print $3 }' | sed 's/@.*//' |
    grep -v -e '^_' -e '^nimfx_profile_' | LC_ALL=C sort |
    diff -u --label "$list" --label "$library" "$list" -
