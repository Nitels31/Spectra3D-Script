// Type confusion: indexing a string with a non-string needle must be a
// runtime error, not a segfault from an unchecked cast.
try { print(5 in "abc") } catch e { print(e) }
try { print(nil in "abc") } catch e { print(e) }
