// Modular exponentiation by squaring, plus Ackermann for deep recursion.
int powmod(int base, int exp, int mod) {
  int result = 1;
  base = base % mod;
  while (exp > 0) {
    if (exp & 1) result = result * base % mod;
    base = base * base % mod;
    exp = exp >> 1;
  }
  return result;
}
int ack(int m, int n) {
  if (m == 0) return n + 1;
  if (n == 0) return ack(m - 1, 1);
  return ack(m - 1, ack(m, n - 1));
}
int main() {
  print(powmod(2, 10, 1000));
  print(powmod(3, 200, 1000000007));
  print(powmod(7, 0, 13));
  print(ack(2, 3));
  print(ack(3, 4));
  return 0;
}
