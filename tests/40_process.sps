// script arguments, seeded random, environment and exit
print(args);

seed(42);
var a = random.range(1, 1000000);
seed(42);
var b = random.range(1, 1000000);
print(a == b);

print(getenv("SPS_DEFINITELY_MISSING_XYZ_123"));
print("before-exit");
exit(0);
print("after-exit");
