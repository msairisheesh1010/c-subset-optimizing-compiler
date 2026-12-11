// Trial division: counts primes below 20000 and prints the last one.
int isPrime(int n) {
  if (n < 2) return 0;
  if (n % 2 == 0) return n == 2;
  for (int d = 3; d * d <= n; d += 2)
    if (n % d == 0) return 0;
  return 1;
}
int main() {
  int count = 0, last = 0;
  for (int n = 0; n < 20000; n++) {
    if (isPrime(n)) {
      count++;
      last = n;
    }
  }
  print(count);
  print(last);
  return 0;
}
