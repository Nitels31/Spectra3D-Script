// INT64 edge cases: each must be a runtime error, never undefined behavior.
try { print(1 << 100) } catch e { print(e) }
try { print(1 << -1) } catch e { print(e) }
try { print(1 << 64) } catch e { print(e) }
try { print((1 << 63) % -1) } catch e { print(e) }
try { print(-(1 << 63)) } catch e { print(e) }
