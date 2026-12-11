// 64-bit constants and wrap-around arithmetic.
int main() {
  int big = 9000000000000000000;
  print(big);
  print(big + big);              // wraps
  print(4294967296 * 4294967296); // 2^64 wraps to 0
  print(123456789123 % 1000);
  int m = 1;
  for (int i = 0; i < 63; i++) m *= 2;
  print(m);                      // most negative 64-bit value
  print(m - 1);
  return 0;
}
