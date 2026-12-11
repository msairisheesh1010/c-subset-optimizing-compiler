// parser.cpp - Tokenizer plus recursive-descent parser for MiniC.
//
// Grammar (informal):
//   program   := function*
//   function  := 'int' ident '(' [ 'int' ident {',' 'int' ident} ] ')' ( block | ';' )
//   stmt      := block | 'int' ident ['=' expr] {',' ident ['=' expr]} ';'
//              | 'if' '(' expr ')' stmt ['else' stmt] | 'while' '(' expr ')' stmt
//              | 'for' '(' [simple] ';' [expr] ';' [simple] ')' stmt
//              | 'return' [expr] ';' | 'break' ';' | 'continue' ';' | simple ';' | ';'
//   simple    := 'int' declaration | expr | ident ('++' | '--')
//   expr      := assignment with C precedence for ?: || && | ^ & == != < <= > >= << >> + - * / %
#include "parser.h"

#include <cctype>
#include <set>
#include <vector>

namespace minicc {

namespace {

enum class Tok { Ident, Number, Punct, End };

struct Token {
  Tok kind;
  std::string text;
  int64_t value = 0;
  int line = 0;
};

std::vector<Token> tokenize(const std::string& s) {
  std::vector<Token> out;
  size_t i = 0;
  int line = 1;
  static const char* multi[] = {"<<=", ">>=", "==", "!=", "<=", ">=", "&&", "||", "<<", ">>", "+=", "-=",
                                "*=",  "/=",  "%=", "&=", "|=", "^=", "++", "--"};
  while (i < s.size()) {
    char c = s[i];
    if (c == '\n') { ++line; ++i; continue; }
    if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }
    if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
      i += 2;
      while (i + 1 < s.size() && !(s[i] == '*' && s[i + 1] == '/')) {
        if (s[i] == '\n') ++line;
        ++i;
      }
      if (i + 1 >= s.size()) throw CompileError(line, "unterminated comment");
      i += 2;
      continue;
    }
    if (c == '#') {  // #include lines etc. are ignored
      while (i < s.size() && s[i] != '\n') ++i;
      continue;
    }
    Token t;
    t.line = line;
    if (std::isalpha(static_cast<unsigned char>(c)) || c == '_') {
      size_t b = i;
      while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '_')) ++i;
      t.kind = Tok::Ident;
      t.text = s.substr(b, i - b);
    } else if (std::isdigit(static_cast<unsigned char>(c))) {
      uint64_t v = 0;
      while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) {
        v = v * 10 + static_cast<uint64_t>(s[i] - '0');
        ++i;
      }
      while (i < s.size() && (s[i] == 'l' || s[i] == 'L' || s[i] == 'u' || s[i] == 'U')) ++i;
      t.kind = Tok::Number;
      t.value = static_cast<int64_t>(v);
    } else {
      t.kind = Tok::Punct;
      for (const char* m : multi) {
        size_t len = std::char_traits<char>::length(m);
        if (s.compare(i, len, m) == 0) {
          t.text = m;
          break;
        }
      }
      if (t.text.empty()) {
        if (std::string("(){};,=+-*/%<>!~&|^?:").find(c) == std::string::npos)
          throw CompileError(line, std::string("unexpected character '") + c + "'");
        t.text = std::string(1, c);
      }
      i += t.text.size();
    }
    out.push_back(t);
  }
  Token end;
  end.kind = Tok::End;
  end.line = line;
  out.push_back(end);
  return out;
}

class Parser {
 public:
  explicit Parser(std::vector<Token> t) : toks_(std::move(t)) {}

  Program parse() {
    Program p;
    while (cur().kind != Tok::End) p.functions.push_back(parseFunction());
    return p;
  }

 private:
  std::vector<Token> toks_;
  size_t pos_ = 0;

  const Token& cur() const { return toks_[pos_]; }
  [[noreturn]] void fail(const std::string& msg) const {
    std::string near = cur().kind == Tok::End ? "end of file" : "'" + cur().text + "'";
    if (cur().kind == Tok::Number) near = std::to_string(cur().value);
    throw CompileError(cur().line, msg + " near " + near);
  }
  bool is(const char* p) const { return (cur().kind == Tok::Punct || cur().kind == Tok::Ident) && cur().text == p; }
  bool accept(const char* p) {
    if (is(p)) { ++pos_; return true; }
    return false;
  }
  void expect(const char* p) {
    if (!accept(p)) fail(std::string("expected '") + p + "'");
  }
  std::string ident() {
    static const std::set<std::string> keywords = {"int", "if", "else", "while", "for", "return", "break", "continue"};
    if (cur().kind != Tok::Ident || keywords.count(cur().text)) fail("expected identifier");
    return toks_[pos_++].text;
  }

  FunctionDecl parseFunction() {
    FunctionDecl f;
    f.line = cur().line;
    if (!accept("int") && !accept("void")) fail("expected 'int' at start of function");
    f.name = ident();
    expect("(");
    if (!accept(")")) {
      if (is("void") && toks_[pos_ + 1].text == ")") {
        ++pos_;
      } else {
        do {
          expect("int");
          f.params.push_back(ident());
        } while (accept(","));
      }
      expect(")");
    }
    if (accept(";")) return f;  // forward declaration
    f.body = parseBlock();
    return f;
  }

  StmtPtr make(StmtKind k) {
    auto s = std::make_unique<Stmt>();
    s->kind = k;
    s->line = cur().line;
    return s;
  }

  StmtPtr parseBlock() {
    auto b = make(StmtKind::Block);
    expect("{");
    while (!accept("}")) {
      if (cur().kind == Tok::End) fail("missing '}'");
      b->body.push_back(parseStmt());
    }
    return b;
  }

  // Declarations with several names become a block of VarDecls (no new scope).
  StmtPtr parseDecl() {
    expect("int");
    auto group = make(StmtKind::Block);
    group->name = "<decl-group>";
    do {
      auto d = make(StmtKind::VarDecl);
      d->name = ident();
      if (accept("=")) d->expr = parseExpr();
      group->body.push_back(std::move(d));
    } while (accept(","));
    if (group->body.size() == 1) return std::move(group->body[0]);
    return group;
  }

  StmtPtr parseSimple() {
    if (is("int")) return parseDecl();
    auto s = make(StmtKind::ExprStmt);
    s->expr = parseExpr();
    return s;
  }

  StmtPtr parseStmt() {
    if (is("{")) return parseBlock();
    if (accept(";")) return make(StmtKind::Empty);
    if (accept("if")) {
      auto s = make(StmtKind::If);
      expect("(");
      s->expr = parseExpr();
      expect(")");
      s->thenS = parseStmt();
      if (accept("else")) s->elseS = parseStmt();
      return s;
    }
    if (accept("while")) {
      auto s = make(StmtKind::While);
      expect("(");
      s->expr = parseExpr();
      expect(")");
      s->thenS = parseStmt();
      return s;
    }
    if (accept("for")) {
      auto s = make(StmtKind::For);
      expect("(");
      if (!is(";")) s->init = parseSimple();
      expect(";");
      if (!is(";")) s->expr = parseExpr();
      expect(";");
      if (!is(")")) s->step = parseExpr();
      expect(")");
      s->thenS = parseStmt();
      return s;
    }
    if (accept("return")) {
      auto s = make(StmtKind::Return);
      if (!is(";")) s->expr = parseExpr();
      expect(";");
      return s;
    }
    if (accept("break")) {
      auto s = make(StmtKind::Break);
      expect(";");
      return s;
    }
    if (accept("continue")) {
      auto s = make(StmtKind::Continue);
      expect(";");
      return s;
    }
    auto s = parseSimple();
    expect(";");
    return s;
  }

  ExprPtr node(ExprKind k, int line) {
    auto e = std::make_unique<Expr>();
    e->kind = k;
    e->line = line;
    return e;
  }

  ExprPtr parseExpr() { return parseAssign(); }

  ExprPtr parseAssign() {
    static const std::set<std::string> ops = {"=", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "<<=", ">>="};
    ExprPtr lhs = parseConditional();
    if (cur().kind == Tok::Punct && ops.count(cur().text)) {
      if (lhs->kind != ExprKind::Variable) fail("left side of assignment must be a variable");
      auto e = node(ExprKind::Assign, cur().line);
      e->op = toks_[pos_++].text;
      e->name = lhs->name;
      e->args.push_back(parseAssign());
      return e;
    }
    return lhs;
  }

  ExprPtr parseConditional() {
    ExprPtr c = parseBinary(0);
    if (is("?")) {
      auto e = node(ExprKind::Conditional, cur().line);
      ++pos_;
      e->args.push_back(std::move(c));
      e->args.push_back(parseExpr());
      expect(":");
      e->args.push_back(parseConditional());
      return e;
    }
    return c;
  }

  static int prec(const std::string& op) {
    static const std::vector<std::set<std::string>> lv = {
        {"||"}, {"&&"}, {"|"}, {"^"}, {"&"}, {"==", "!="}, {"<", "<=", ">", ">="}, {"<<", ">>"}, {"+", "-"}, {"*", "/", "%"}};
    for (size_t i = 0; i < lv.size(); ++i)
      if (lv[i].count(op)) return static_cast<int>(i);
    return -1;
  }

  ExprPtr parseBinary(int minPrec) {
    ExprPtr lhs = parseUnary();
    while (cur().kind == Tok::Punct) {
      int p = prec(cur().text);
      if (p < 0 || p < minPrec) break;
      std::string op = cur().text;
      int line = cur().line;
      ++pos_;
      ExprPtr rhs = parseBinary(p + 1);
      auto e = node(op == "&&" ? ExprKind::LogicalAnd : op == "||" ? ExprKind::LogicalOr : ExprKind::Binary, line);
      e->op = op;
      e->args.push_back(std::move(lhs));
      e->args.push_back(std::move(rhs));
      lhs = std::move(e);
    }
    return lhs;
  }

  ExprPtr parseUnary() {
    int line = cur().line;
    if (is("-") || is("!") || is("~") || is("+")) {
      std::string op = toks_[pos_++].text;
      ExprPtr a = parseUnary();
      if (op == "+") return a;
      auto e = node(ExprKind::Unary, line);
      e->op = op;
      e->args.push_back(std::move(a));
      return e;
    }
    if (is("++") || is("--")) {  // ++x  ==>  x += 1
      std::string op = toks_[pos_++].text;
      std::string name = ident();
      return incDec(name, op, line);
    }
    return parsePostfix();
  }

  ExprPtr incDec(const std::string& name, const std::string& op, int line) {
    auto e = node(ExprKind::Assign, line);
    e->op = op == "++" ? "+=" : "-=";
    e->name = name;
    auto one = node(ExprKind::Number, line);
    one->value = 1;
    e->args.push_back(std::move(one));
    return e;
  }

  ExprPtr parsePostfix() {
    int line = cur().line;
    if (cur().kind == Tok::Number) {
      auto e = node(ExprKind::Number, line);
      e->value = toks_[pos_++].value;
      return e;
    }
    if (accept("(")) {
      ExprPtr e = parseExpr();
      expect(")");
      return e;
    }
    std::string name = ident();
    if (accept("(")) {
      auto e = node(ExprKind::Call, line);
      e->name = name;
      if (!accept(")")) {
        do { e->args.push_back(parseAssign()); } while (accept(","));
        expect(")");
      }
      return e;
    }
    if (is("++") || is("--")) {
      // x++ / x--: irgen stores x + 1 (or x - 1) and yields the old value.
      std::string op = toks_[pos_++].text;
      auto e = incDec(name, op, line);
      e->op += "post";
      return e;
    }
    auto e = node(ExprKind::Variable, line);
    e->name = name;
    return e;
  }
};

}  // namespace

Program parseProgram(const std::string& source) {
  Parser p(tokenize(source));
  return p.parse();
}

}  // namespace minicc
