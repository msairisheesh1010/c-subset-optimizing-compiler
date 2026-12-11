// expect-error: 'f' expects 2 arguments, got 1
int f(int a, int b) { return a + b; }
int main() { return f(1); }
