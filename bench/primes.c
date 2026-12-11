int isPrime(int n) {
  if (n < 2) return 0;
  if (n % 2 == 0) return n == 2;
  for (int d = 3; d * d <= n; d += 2)
    if (n % d == 0) return 0;
  return 1;
}
int main() {
  int count = 0;
  for (int n = 0; n < 400000; n++) count += isPrime(n);
  print(count);
  return 0;
}
