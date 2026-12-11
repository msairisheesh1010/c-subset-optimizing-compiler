// break, continue, nested loops and for(;;).
int main() {
  int total = 0;
  for (int i = 0; i < 10; i++) {
    if (i % 3 == 0) continue;
    for (int j = 0; j < 10; j++) {
      if (j > i) break;
      total += i * j;
    }
  }
  print(total);
  int n = 0;
  for (;;) {
    n++;
    if (n * n > 500) break;
  }
  print(n);
  int k = 10, evens = 0;
  while (k-- > 0) {
    if (k % 2) continue;
    evens++;
  }
  print(evens);
  print(k);
  return 0;
}
