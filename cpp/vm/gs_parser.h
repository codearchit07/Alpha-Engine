
#pragma once
#include "gs_ast.h"

class Parser {
    vector<Token> tokens_;
    size_t        cur_{0};
    string        currentNamespace_;
    vector<unique_ptr<Stmt>> pendingNestedClasses_;
    bool inStruct_{false};
    bool pendingAsync_{false};      // `async` seen before the member being parsed
    int  lockDepth_{0};             // >0 while parsing the body of a lock statement
    int  lockCounter_{0};
    int  asyncDepth_{0};            // >0 while parsing the body of an async method (`await` is an operator there)
    bool sawYield_{false};          // a `yield` statement was parsed in the current method body          // members of a struct are public unless marked private/protected
    // [TypeArgs] methods: names of generic methods whose call-site type arguments are passed
    // to them as trailing String arguments (see Parser::parseProgram / the call-site parse).
    unordered_set<string> typeArgMethods_;
    vector<string>        pendingTypeArgs_;      // type arguments of the call being parsed
    int                   pendingTypeArgLine_{0}, pendingTypeArgCol_{0};

    const Token& peek(int offset = 0) const;
    const Token& prev() const;
    bool         atEnd()        const;
    bool         check(TT tt)   const;
    const Token& advance();
    bool         match(TT tt);
    bool         matchAny(initializer_list<TT> ts);
    const Token& consume(TT tt, const string& msg);
    [[noreturn]] void failAt(const Token& t, const string& code, const string& msg,
                             const string& hint = "", const string& expected = "") const;
    [[noreturn]] void failAfterPrev(const string& code, const string& msg,
                                    const string& hint = "", const string& expected = "") const;
    static string describeToken(const Token& t);
    static string tokenTypeText(TT tt);
    bool         isLVal(const Expr* e) const;

    size_t skipGenericLookahead(size_t idx) const;

    AttributeList parseAttributes();

    string parseTypeName();
    string parseName(const string& ctx);
    string parseBaseTypeName();
    void skipGenericArgList();
    vector<string> lastTypeArgs_;
    vector<string> lastBaseArgs_;     // type arguments of the most recent parseTypeName()
    string parseTypeNameT(vector<string>& argsOut) { string t = parseTypeName(); argsOut = lastTypeArgs_; return t; }
    bool parseTypeArgList(vector<string>& out);

    unique_ptr<Stmt> decl(bool topLevel = true);
    unique_ptr<Stmt> structDecl();
    unique_ptr<Stmt> delegateDecl();
    unique_ptr<Stmt> classDecl(AttributeList attrs, const string& outerMangledPrefix = "");
    unique_ptr<Stmt> interfaceDecl();
    unique_ptr<Stmt> extensionDecl();
    unique_ptr<Stmt> funcDecl(AttributeList attrs = {});
    unique_ptr<Stmt> funcDeclLegacy();
    unique_ptr<Stmt> varDecl(bool needSemi = true);

    ClassMember parseClassMember();
    ClassMember parseClassMemberWith(AttributeList attrs, bool memberPublic, bool memberPrivate);
    ClassMember parseField(bool isPublic, bool isStatic, AttributeList attrs,
                            const string& typeName, const string& firstName);
    ClassMember parseMethod(bool isPublic, bool isStatic, bool isOverride,
                             AttributeList attrs, const string& retType, const string& name);
    ClassMember parseAsmMethod(bool isPublic, bool isStatic,
                                AttributeList attrs, const string& retType, const string& name);
    unique_ptr<PropertyDecl> parseProperty(const string& typeName, const string& propName);
    unique_ptr<DtorDecl>     parseDtor();

    unique_ptr<Stmt> asmStmt();

    unique_ptr<Stmt> stmt();
    unique_ptr<Stmt> ifStmt();
    unique_ptr<Stmt> whileStmt();
    unique_ptr<Stmt> forStmt();
    unique_ptr<Stmt> retStmt();
    unique_ptr<Stmt> throwStmt();
    unique_ptr<Stmt> tryCatchStmt();
    unique_ptr<Stmt> printStmt();
    unique_ptr<Stmt> exprStmt(bool needSemi = true);

    vector<unique_ptr<Stmt>> blockBody();
    vector<unique_ptr<Stmt>> blockRest();

    unique_ptr<Expr> expr();
    unique_ptr<Expr> parseExpr() { return expr(); }
    unique_ptr<Expr> assign();
    unique_ptr<Expr> ternary();
    static bool exprHasRootSafeNav(const Expr* e);
    unique_ptr<Expr> orExpr();
    unique_ptr<Expr> andExpr();
    unique_ptr<Expr> bitOrExpr();
    unique_ptr<Expr> bitXorExpr();
    unique_ptr<Expr> bitAndExpr();
    unique_ptr<Expr> eqExpr();
    unique_ptr<Expr> inExpr();
    unique_ptr<Expr> cmpExpr();
    unique_ptr<Expr> shiftExpr();
    unique_ptr<Expr> addExpr();
    unique_ptr<Expr> mulExpr();
    unique_ptr<Expr> unaryExpr();
    unique_ptr<Expr> unaryExprImpl();
    unique_ptr<Expr> postfixExpr();
    unique_ptr<Expr> postfixExprImpl();
    unique_ptr<Expr> primaryExpr();

public:
    explicit Parser(vector<Token> toks) : tokens_(move(toks)) {}

    // Every declared NAME the parser saw, with its source position — used by the
    // migration tool (tools/gs_decls) to rename identifiers precisely.
    struct DeclRecord {
        string kind;            // class struct interface enum delegate enumerator field method property imethod structfield
        string name;
        int    line{0}, col{0};
        bool   isPublic{false}, isStatic{false};
    };
    vector<DeclRecord> declLog;
    void logDecl(const char* kind, const Token& t, const string& name = "") {
        declLog.push_back({kind, name.empty() ? t.lexeme : name, t.line, t.col, false, false});
    }
    vector<unique_ptr<Stmt>> parseProgram();
};

