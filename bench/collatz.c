int main() {
  int best = 0, arg = 0;
  for (int i = 1; i < 300000; i++) {
    int n = i, s = 0;
    while (n != 1) {
      if (n & 1) n = 3 * n + 1;
      else n = n >> 1;
      s++;
    }
    if (s > best) { best = s; arg = i; }
  }
  print(arg);
  print(best);
  return 0;
}
