// Euclid's algorithm with a while loop, and lcm built on top of it.
int gcd(int a, int b) {
  while (b != 0) {
    int t = a % b;
    a = b;
    b = t;
  }
  return a;
}
int lcm(int a, int b) { return a / gcd(a, b) * b; }
int main() {
  print(gcd(1071, 462));
  print(gcd(17, 5));
  print(lcm(4, 6));
  print(lcm(21, 6));
  int acc = 1;
  for (int k = 1; k <= 20; k++) acc = lcm(acc, k);
  print(acc);  // smallest number divisible by 1..20
  return 0;
}
