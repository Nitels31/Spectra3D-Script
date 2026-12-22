// postfix flags: -$ex (raw float result) and -$noE (full decimal printing)
double a = 0.1 + 0.2
double b = 0.1 + 0.2 -$ex
print(a == 0.3, b == 0.3)

// ++/-- as standalone statements and in expressions
var c = 5
c--
--c
print(c, ++c, c++)
print(c)

// -$noE prints the full decimal form instead of scientific notation
var big = 10000000000000.0 * 10000000.0
print(big -$noE)
