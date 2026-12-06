// shader_parse.c: recursive-descent parser of the bmf shader language (task 3-01). Builds the AST
// of shader.h on the arena; names stay unresolved (shader_check.c resolves them). Grammar in
// shaders/README.md. Binary operators use precedence climbing with C's precedence table.
// Errors: the first one stops the parse; after it every token reads as end of file, so every
// loop below ends.

typedef struct shader_parser {
    shader_lexer lx;
    bmf_arena* arena;
    bmf_shader_diag* diag;
    bmf_shader_module* module;
    bmf_shader_decl* last_decl;
    i32 depth;
} shader_parser;

static b32 shader_failed(const shader_parser* p) { return p->diag->error != BMF_SHADER_OK; }
static const shader_token* shader_tok0(shader_parser* p) { return shader_peek(&p->lx, 0); }
static b32 shader_at(shader_parser* p, shader_tok kind) { return shader_peek(&p->lx, 0)->kind == kind; }

// "identifier 'foo'", "integer literal '12'", "';'", "end of file".
static void shader_describe_token(const shader_token* t, char* buf, i32 capacity) {
    if (t->kind == TOK_IDENT || t->kind == TOK_INT || t->kind == TOK_FLOAT || t->kind == TOK_TYPE)
        bmf_fmt_buf(buf, capacity, "%s '%S'", SHADER_TOKEN_TEXT[t->kind], t->text);
    else
        bmf_fmt_buf(buf, capacity, "%s", SHADER_TOKEN_TEXT[t->kind]);
}

static void shader_error_expected(shader_parser* p, const char* expected) {
    const shader_token* t = shader_tok0(p);
    if (shader_failed(p)) return;
    char found[120];
    shader_describe_token(t, found, (i32)sizeof found);
    bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_SYNTAX, t->line, t->column, "expected %s, found %s", expected, found);
}

// Consumes a token of `kind` or reports "expected <its text>". Returns 1 when consumed.
static b32 shader_expect(shader_parser* p, shader_tok kind) {
    if (shader_at(p, kind)) { shader_next(&p->lx); return 1; }
    shader_error_expected(p, SHADER_TOKEN_TEXT[kind]);
    return 0;
}

static b32 shader_accept(shader_parser* p, shader_tok kind) {
    if (!shader_at(p, kind)) return 0;
    shader_next(&p->lx);
    return 1;
}

static b32 shader_enter(shader_parser* p) {
    if (++p->depth <= BMF_SHADER_MAX_DEPTH) return 1;
    const shader_token* t = shader_tok0(p);
    bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_NESTING, t->line, t->column, "nested more than %i levels deep", (i32)BMF_SHADER_MAX_DEPTH);
    return 0;
}

static bmf_shader_expr* shader_new_expr(shader_parser* p, bmf_shader_expr_kind kind, const shader_token* at) {
    bmf_shader_expr* e = (bmf_shader_expr*)bmf_arena_push_zero(p->arena, (i64)sizeof *e, 8);
    e->kind = (u8)kind;
    e->line = at->line;
    e->column = at->column;
    return e;
}

static bmf_shader_stmt* shader_new_stmt(shader_parser* p, bmf_shader_stmt_kind kind, i32 line, i32 column) {
    bmf_shader_stmt* s = (bmf_shader_stmt*)bmf_arena_push_zero(p->arena, (i64)sizeof *s, 8);
    s->kind = (u8)kind;
    s->line = line;
    s->column = column;
    return s;
}

static bmf_shader_var* shader_new_var(shader_parser* p, bmf_shader_var_kind kind) {
    bmf_shader_var* v = (bmf_shader_var*)bmf_arena_push_zero(p->arena, (i64)sizeof *v, 8);
    v->kind = (u8)kind;
    return v;
}

// An identifier: copies its text and position. Returns 0 (with an error) when the token is not one.
static b32 shader_parse_name(shader_parser* p, bmf_str* name, i32* line, i32* column, const char* what) {
    if (!shader_at(p, TOK_IDENT)) { shader_error_expected(p, what); return 0; }
    shader_token t = shader_next(&p->lx);
    *name = t.text;
    *line = t.line;
    *column = t.column;
    return 1;
}

// type := builtin type | struct name. A struct name stays unresolved (base STRUCT, name kept).
static b32 shader_parse_type(shader_parser* p, bmf_shader_type* type, bmf_str* type_name, i32* line, i32* column) {
    const shader_token* t = shader_tok0(p);
    *line = t->line;
    *column = t->column;
    if (t->kind == TOK_TYPE) {
        *type = t->type;
        *type_name = t->text;
        shader_next(&p->lx);
        return 1;
    }
    if (t->kind == TOK_IDENT) {
        type->base = BMF_SHADER_BASE_STRUCT;
        type->width = 1;
        type->struct_index = 0;
        *type_name = t->text;
        shader_next(&p->lx);
        return 1;
    }
    shader_error_expected(p, "a type");
    return 0;
}

// An integer literal inside attr(N), target(N), uniform(N), ...: clamped to i32 (range checked later).
static i32 shader_parse_slot(shader_parser* p) {
    if (!shader_expect(p, TOK_LPAREN)) return 0;
    i32 value = 0;
    if (shader_at(p, TOK_INT)) {
        shader_token t = shader_next(&p->lx);
        value = t.int_value > 0x7FFFFFFFull ? 0x7FFFFFFF : (i32)t.int_value;
    } else {
        shader_error_expected(p, "a slot number");
    }
    shader_expect(p, TOK_RPAREN);
    return value;
}

// ---------------------------------------------------------------- expressions
static bmf_shader_expr* shader_parse_expression(shader_parser* p);

// Binary operator precedence (C's), 0 = not a binary operator.
static i32 shader_binary_precedence(shader_tok kind, bmf_shader_op* op) {
    switch (kind) {
    case TOK_OR:      *op = BMF_SHADER_OP_OR;      return 1;
    case TOK_AND:     *op = BMF_SHADER_OP_AND;     return 2;
    case TOK_PIPE:    *op = BMF_SHADER_OP_BIT_OR;  return 3;
    case TOK_CARET:   *op = BMF_SHADER_OP_BIT_XOR; return 4;
    case TOK_AMP:     *op = BMF_SHADER_OP_BIT_AND; return 5;
    case TOK_EQ:      *op = BMF_SHADER_OP_EQ;      return 6;
    case TOK_NE:      *op = BMF_SHADER_OP_NE;      return 6;
    case TOK_LT:      *op = BMF_SHADER_OP_LT;      return 7;
    case TOK_LE:      *op = BMF_SHADER_OP_LE;      return 7;
    case TOK_GT:      *op = BMF_SHADER_OP_GT;      return 7;
    case TOK_GE:      *op = BMF_SHADER_OP_GE;      return 7;
    case TOK_SHL:     *op = BMF_SHADER_OP_SHL;     return 8;
    case TOK_SHR:     *op = BMF_SHADER_OP_SHR;     return 8;
    case TOK_PLUS:    *op = BMF_SHADER_OP_ADD;     return 9;
    case TOK_MINUS:   *op = BMF_SHADER_OP_SUB;     return 9;
    case TOK_STAR:    *op = BMF_SHADER_OP_MUL;     return 10;
    case TOK_SLASH:   *op = BMF_SHADER_OP_DIV;     return 10;
    case TOK_PERCENT: *op = BMF_SHADER_OP_MOD;     return 10;
    default:          *op = BMF_SHADER_OP_NONE;    return 0;
    }
}

// '(' [expr {',' expr}] ')' into e->args.
static void shader_parse_args(shader_parser* p, bmf_shader_expr* e) {
    bmf_shader_expr* args[BMF_SHADER_MAX_ARGS];
    i32 count = 0;
    shader_expect(p, TOK_LPAREN);
    if (!shader_at(p, TOK_RPAREN)) {
        for (;;) {
            if (shader_failed(p)) return;
            bmf_shader_expr* arg = shader_parse_expression(p);
            if (shader_failed(p)) return;
            if (count == BMF_SHADER_MAX_ARGS) {
                bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_LIMIT, arg->line, arg->column, "more than %i arguments", (i32)BMF_SHADER_MAX_ARGS);
                return;
            }
            args[count++] = arg;
            if (!shader_accept(p, TOK_COMMA)) break;
        }
    }
    shader_expect(p, TOK_RPAREN);
    e->arg_count = count;
    e->args = (bmf_shader_expr**)bmf_arena_push_aligned(p->arena, (i64)(count > 0 ? count : 1) * (i64)sizeof(bmf_shader_expr*), 8);
    for (i32 i = 0; i < count; i++) e->args[i] = args[i];
}

static bmf_shader_expr* shader_parse_primary(shader_parser* p) {
    shader_token t = *shader_tok0(p);
    switch (t.kind) {
    case TOK_INT: {
        shader_next(&p->lx);
        bmf_shader_expr* e = shader_new_expr(p, BMF_SHADER_EXPR_INT, &t);
        e->int_value = t.int_value;
        if (t.is_unsigned) { e->type.base = BMF_SHADER_BASE_UINT; e->type.width = 1; }   // the checker keeps a suffixed literal uint
        e->name = t.text;
        return e;
    }
    case TOK_FLOAT: {
        shader_next(&p->lx);
        bmf_shader_expr* e = shader_new_expr(p, BMF_SHADER_EXPR_FLOAT, &t);
        e->float_value = t.float_value;
        e->name = t.text;
        return e;
    }
    case TOK_TRUE: case TOK_FALSE: {
        shader_next(&p->lx);
        bmf_shader_expr* e = shader_new_expr(p, BMF_SHADER_EXPR_BOOL, &t);
        e->int_value = t.kind == TOK_TRUE;
        return e;
    }
    case TOK_IDENT: {
        shader_next(&p->lx);
        if (shader_at(p, TOK_LPAREN)) {
            bmf_shader_expr* e = shader_new_expr(p, BMF_SHADER_EXPR_CALL, &t);
            e->name = t.text;
            shader_parse_args(p, e);
            return e;
        }
        bmf_shader_expr* e = shader_new_expr(p, BMF_SHADER_EXPR_NAME, &t);
        e->name = t.text;
        return e;
    }
    case TOK_TYPE: {
        shader_next(&p->lx);
        bmf_shader_expr* e = shader_new_expr(p, BMF_SHADER_EXPR_CONSTRUCT, &t);
        e->construct_type = t.type;
        e->name = t.text;
        shader_parse_args(p, e);
        return e;
    }
    case TOK_LPAREN: {
        shader_next(&p->lx);
        bmf_shader_expr* e = shader_parse_expression(p);
        shader_expect(p, TOK_RPAREN);
        return e;
    }
    default: {
        shader_error_expected(p, "an expression");
        return shader_new_expr(p, BMF_SHADER_EXPR_BOOL, &t);   // a placeholder: the parse has failed
    }
    }
}

// Each '.' counts as one nesting level (see shader_parse_binary).
static bmf_shader_expr* shader_parse_postfix(shader_parser* p) {
    bmf_shader_expr* e = shader_parse_primary(p);
    i32 added = 0;
    for (;;) {
        if (shader_failed(p)) break;
        if (shader_at(p, TOK_DOT)) {
            shader_token dot = shader_next(&p->lx);
            added++;
            if (!shader_enter(p)) break;
            bmf_shader_expr* member = shader_new_expr(p, BMF_SHADER_EXPR_MEMBER, &dot);
            member->operand = e;
            e = member;
            i32 line = 0, column = 0;
            if (!shader_parse_name(p, &member->name, &line, &column, "a member name after '.'")) break;
            member->line = line;
            member->column = column;
            continue;
        }
        if (shader_at(p, TOK_LBRACKET)) {
            const shader_token* t = shader_tok0(p);
            bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_SYNTAX, t->line, t->column, "no indexing: use swizzles (.x .y .z .w)");
            break;
        }
        if (shader_at(p, TOK_LPAREN)) {
            const shader_token* t = shader_tok0(p);
            bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_SYNTAX, t->line, t->column, "only functions, intrinsics and types can be called");
            break;
        }
        break;
    }
    p->depth -= added;
    return e;
}

static bmf_shader_expr* shader_parse_unary(shader_parser* p) {
    if (!shader_enter(p)) return shader_new_expr(p, BMF_SHADER_EXPR_BOOL, shader_tok0(p));
    bmf_shader_expr* result;
    const shader_token* t = shader_tok0(p);
    bmf_shader_op op = t->kind == TOK_MINUS ? BMF_SHADER_OP_NEG : t->kind == TOK_BANG ? BMF_SHADER_OP_NOT : t->kind == TOK_TILDE ? BMF_SHADER_OP_BIT_NOT : BMF_SHADER_OP_NONE;
    if (op != BMF_SHADER_OP_NONE) {
        shader_token op_token = shader_next(&p->lx);
        result = shader_new_expr(p, BMF_SHADER_EXPR_UNARY, &op_token);
        result->op = (u8)op;
        result->operand = shader_parse_unary(p);
    } else {
        result = shader_parse_postfix(p);
    }
    p->depth--;
    return result;
}

// Each operator of a chain (a + b + c ...) counts as one nesting level: the tree is as deep as
// the chain is long, and the checker recurses over it.
static bmf_shader_expr* shader_parse_binary(shader_parser* p, i32 min_precedence) {
    bmf_shader_expr* left = shader_parse_unary(p);
    i32 added = 0;
    for (;;) {
        if (shader_failed(p)) break;
        bmf_shader_op op;
        i32 precedence = shader_binary_precedence((shader_tok)shader_tok0(p)->kind, &op);
        if (precedence == 0 || precedence < min_precedence) break;
        shader_token op_token = shader_next(&p->lx);
        added++;
        if (!shader_enter(p)) break;
        bmf_shader_expr* e = shader_new_expr(p, BMF_SHADER_EXPR_BINARY, &op_token);
        e->op = (u8)op;
        e->operand = left;
        e->operand2 = shader_parse_binary(p, precedence + 1);   // left-associative
        left = e;
    }
    p->depth -= added;
    return left;
}

static bmf_shader_expr* shader_parse_expression(shader_parser* p) {
    if (!shader_enter(p)) return shader_new_expr(p, BMF_SHADER_EXPR_BOOL, shader_tok0(p));
    bmf_shader_expr* condition = shader_parse_binary(p, 1);
    bmf_shader_expr* result = condition;
    if (!shader_failed(p) && shader_at(p, TOK_QUESTION)) {
        shader_token question = shader_next(&p->lx);
        result = shader_new_expr(p, BMF_SHADER_EXPR_SELECT, &question);
        result->operand = condition;
        result->operand2 = shader_parse_expression(p);
        shader_expect(p, TOK_COLON);
        result->operand3 = shader_parse_expression(p);   // right-associative: a ? b : c ? d : e
    }
    p->depth--;
    return result;
}

// ---------------------------------------------------------------- statements
static bmf_shader_stmt* shader_parse_statement(shader_parser* p);

static b32 shader_assign_op(shader_tok kind, bmf_shader_op* op) {
    switch (kind) {
    case TOK_ASSIGN:     *op = BMF_SHADER_OP_NONE;    return 1;
    case TOK_ADD_ASSIGN: *op = BMF_SHADER_OP_ADD;     return 1;
    case TOK_SUB_ASSIGN: *op = BMF_SHADER_OP_SUB;     return 1;
    case TOK_MUL_ASSIGN: *op = BMF_SHADER_OP_MUL;     return 1;
    case TOK_DIV_ASSIGN: *op = BMF_SHADER_OP_DIV;     return 1;
    case TOK_MOD_ASSIGN: *op = BMF_SHADER_OP_MOD;     return 1;
    case TOK_AND_ASSIGN: *op = BMF_SHADER_OP_BIT_AND; return 1;
    case TOK_OR_ASSIGN:  *op = BMF_SHADER_OP_BIT_OR;  return 1;
    case TOK_XOR_ASSIGN: *op = BMF_SHADER_OP_BIT_XOR; return 1;
    case TOK_SHL_ASSIGN: *op = BMF_SHADER_OP_SHL;     return 1;
    case TOK_SHR_ASSIGN: *op = BMF_SHADER_OP_SHR;     return 1;
    default:             *op = BMF_SHADER_OP_NONE;    return 0;
    }
}

// target (= | op=) value, or target++ / target-- (no ';').
static bmf_shader_stmt* shader_parse_assignment(shader_parser* p) {
    const shader_token* first = shader_tok0(p);
    bmf_shader_stmt* s = shader_new_stmt(p, BMF_SHADER_STMT_ASSIGN, first->line, first->column);
    s->target = shader_parse_unary(p);
    if (shader_failed(p)) return s;
    shader_token t = *shader_tok0(p);
    bmf_shader_op op;
    if (t.kind == TOK_INC || t.kind == TOK_DEC) {
        shader_next(&p->lx);
        s->op = (u8)(t.kind == TOK_INC ? BMF_SHADER_OP_ADD : BMF_SHADER_OP_SUB);
        s->value = shader_new_expr(p, BMF_SHADER_EXPR_INT, &t);
        s->value->int_value = 1;
        return s;
    }
    if (!shader_assign_op((shader_tok)t.kind, &op)) {
        // The target is a unary expression: `a + b = c` stops here at '+'; `f(x);` at ';'.
        shader_error_expected(p, "an assignment ('=', '+=', ..., '++' or '--'): a statement that only computes a value has no effect");
        return s;
    }
    shader_next(&p->lx);
    s->op = (u8)op;
    s->value = shader_parse_expression(p);
    return s;
}

// [const] type name [= value] {, name [= value]} ;   -> a chain of VAR statements.
static bmf_shader_stmt* shader_parse_declaration(shader_parser* p, b32 is_const) {
    bmf_shader_type type;
    bmf_str type_name;
    i32 type_line = 0, type_column = 0;
    if (!shader_parse_type(p, &type, &type_name, &type_line, &type_column)) return 0;
    bmf_shader_stmt* first = 0;
    bmf_shader_stmt* last = 0;
    for (;;) {
        if (shader_failed(p)) return first;
        bmf_shader_var* v = shader_new_var(p, is_const ? BMF_SHADER_VAR_LOCAL_CONST : BMF_SHADER_VAR_LOCAL);
        v->type = type;
        v->type_name = type_name;
        v->type_line = type_line;
        v->type_column = type_column;
        if (!shader_parse_name(p, &v->name, &v->line, &v->column, "a variable name")) return first;
        if (shader_accept(p, TOK_ASSIGN)) v->init = shader_parse_expression(p);
        bmf_shader_stmt* s = shader_new_stmt(p, BMF_SHADER_STMT_VAR, v->line, v->column);
        s->var = v;
        if (last) last->next = s; else first = s;
        last = s;
        if (!shader_accept(p, TOK_COMMA)) break;
    }
    shader_expect(p, TOK_SEMI);
    return first;
}

// The body of if / else / for: any statement but a declaration.
static bmf_shader_stmt* shader_parse_body(shader_parser* p, const char* owner) {
    const shader_token* t = shader_tok0(p);
    if (t->kind == TOK_CONST || t->kind == TOK_TYPE || (t->kind == TOK_IDENT && shader_peek(&p->lx, 1)->kind == TOK_IDENT)) {
        bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_SYNTAX, t->line, t->column, "a declaration cannot be the body of '%s': use braces", owner);
        return 0;
    }
    return shader_parse_statement(p);
}

static bmf_shader_stmt* shader_parse_block(shader_parser* p) {
    const shader_token* open = shader_tok0(p);
    bmf_shader_stmt* block = shader_new_stmt(p, BMF_SHADER_STMT_BLOCK, open->line, open->column);
    if (!shader_expect(p, TOK_LBRACE)) return block;
    bmf_shader_stmt* last = 0;
    while (!shader_failed(p) && !shader_at(p, TOK_RBRACE) && !shader_at(p, TOK_EOF)) {
        bmf_shader_stmt* s = shader_parse_statement(p);
        if (!s) break;
        if (last) last->next = s; else block->first = s;
        last = s;
        while (last->next) last = last->next;   // a declaration is a chain of VAR statements
    }
    const shader_token* close = shader_tok0(p);
    block->end_line = close->line;
    block->end_column = close->column;
    shader_expect(p, TOK_RBRACE);
    return block;
}

static bmf_shader_stmt* shader_parse_for(shader_parser* p) {
    shader_token keyword = shader_next(&p->lx);
    bmf_shader_stmt* s = shader_new_stmt(p, BMF_SHADER_STMT_FOR, keyword.line, keyword.column);
    shader_expect(p, TOK_LPAREN);
    if (shader_failed(p)) return s;
    if (!shader_at(p, TOK_TYPE)) {
        const shader_token* t = shader_tok0(p);
        bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_LOOP, t->line, t->column, "a loop declares its counter: for (int i = 0; i < N; i++)");
        return s;
    }
    shader_token type = shader_next(&p->lx);
    bmf_shader_var* counter = shader_new_var(p, BMF_SHADER_VAR_COUNTER);
    counter->type = type.type;
    counter->type_name = type.text;
    counter->type_line = type.line;
    counter->type_column = type.column;
    if (!shader_parse_name(p, &counter->name, &counter->line, &counter->column, "the loop counter's name")) return s;
    if (!shader_expect(p, TOK_ASSIGN)) return s;
    counter->init = shader_parse_expression(p);
    s->var = counter;
    shader_expect(p, TOK_SEMI);
    if (shader_failed(p)) return s;
    s->condition = shader_parse_expression(p);
    shader_expect(p, TOK_SEMI);
    if (shader_failed(p)) return s;
    s->step = shader_parse_assignment(p);
    shader_expect(p, TOK_RPAREN);
    if (shader_failed(p)) return s;
    s->first = shader_parse_body(p, "for");
    return s;
}

static bmf_shader_stmt* shader_parse_statement(shader_parser* p) {
    if (!shader_enter(p)) return 0;
    bmf_shader_stmt* result = 0;
    const shader_token* t = shader_tok0(p);
    i32 line = t->line, column = t->column;
    switch (t->kind) {
    case TOK_LBRACE:
        result = shader_parse_block(p);
        break;
    case TOK_IF: {
        shader_next(&p->lx);
        result = shader_new_stmt(p, BMF_SHADER_STMT_IF, line, column);
        shader_expect(p, TOK_LPAREN);
        if (shader_failed(p)) break;
        result->condition = shader_parse_expression(p);
        shader_expect(p, TOK_RPAREN);
        if (shader_failed(p)) break;
        result->first = shader_parse_body(p, "if");
        if (!shader_failed(p) && shader_accept(p, TOK_ELSE)) result->second = shader_parse_body(p, "else");
        break;
    }
    case TOK_FOR:
        result = shader_parse_for(p);
        break;
    case TOK_RETURN: {
        shader_next(&p->lx);
        result = shader_new_stmt(p, BMF_SHADER_STMT_RETURN, line, column);
        if (shader_at(p, TOK_SEMI)) {
            bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_RETURN, line, column, "'return' needs a value: every function returns one");
            break;
        }
        result->value = shader_parse_expression(p);
        shader_expect(p, TOK_SEMI);
        break;
    }
    case TOK_CONST:
        shader_next(&p->lx);
        result = shader_parse_declaration(p, 1);
        break;
    case TOK_TYPE:
        result = shader_parse_declaration(p, 0);
        break;
    case TOK_SEMI:
        bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_SYNTAX, line, column, "empty statement ';'");
        break;
    case TOK_ELSE:
        bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_SYNTAX, line, column, "'else' without an 'if'");
        break;
    default:
        if (t->kind == TOK_IDENT && shader_peek(&p->lx, 1)->kind == TOK_IDENT) { result = shader_parse_declaration(p, 0); break; }
        result = shader_parse_assignment(p);
        shader_expect(p, TOK_SEMI);
        break;
    }
    p->depth--;
    return result;
}

// ---------------------------------------------------------------- top level
static void shader_add_decl(shader_parser* p, bmf_shader_decl* d) {
    if (p->last_decl) p->last_decl->next = d; else p->module->first = d;
    p->last_decl = d;
}

static bmf_shader_decl* shader_new_decl(shader_parser* p, bmf_shader_decl_kind kind) {
    bmf_shader_decl* d = (bmf_shader_decl*)bmf_arena_push_zero(p->arena, (i64)sizeof *d, 8);
    d->kind = (u8)kind;
    return d;
}

// struct name { [flat] type name [: semantic]; ... };
static void shader_parse_struct(shader_parser* p) {
    shader_next(&p->lx);
    bmf_shader_module* m = p->module;
    bmf_shader_struct* st = (bmf_shader_struct*)bmf_arena_push_zero(p->arena, (i64)sizeof *st, 8);
    if (!shader_parse_name(p, &st->name, &st->line, &st->column, "a struct name")) return;
    if (m->struct_count == BMF_SHADER_MAX_STRUCTS) {
        bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_LIMIT, st->line, st->column, "more than %i structs", (i32)BMF_SHADER_MAX_STRUCTS);
        return;
    }
    m->structs[m->struct_count++] = st;
    bmf_shader_decl* d = shader_new_decl(p, BMF_SHADER_DECL_STRUCT);
    d->structure = st;
    shader_add_decl(p, d);
    if (!shader_expect(p, TOK_LBRACE)) return;
    while (!shader_failed(p) && !shader_at(p, TOK_RBRACE)) {
        const shader_token* t = shader_tok0(p);
        if (st->member_count == BMF_SHADER_MAX_MEMBERS) {
            bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_LIMIT, t->line, t->column, "more than %i members in struct '%S'", (i32)BMF_SHADER_MAX_MEMBERS, st->name);
            return;
        }
        bmf_shader_member* member = &st->members[st->member_count++];
        member->location = -1;
        member->flat = (u8)shader_accept(p, TOK_FLAT);
        if (!shader_parse_type(p, &member->type, &member->type_name, &member->type_line, &member->type_column)) return;
        if (!shader_parse_name(p, &member->name, &member->line, &member->column, "a member name")) return;
        if (shader_accept(p, TOK_COLON)) {
            bmf_str semantic;
            if (!shader_parse_name(p, &semantic, &member->semantic_line, &member->semantic_column, "a semantic (attr(N), position, vertex_index, target(N))")) return;
            if (bmf_str_eq_cstr(semantic, "attr")) { member->semantic = BMF_SHADER_SEMANTIC_ATTR; member->semantic_index = shader_parse_slot(p); }
            else if (bmf_str_eq_cstr(semantic, "target")) { member->semantic = BMF_SHADER_SEMANTIC_TARGET; member->semantic_index = shader_parse_slot(p); }
            else if (bmf_str_eq_cstr(semantic, "position")) member->semantic = BMF_SHADER_SEMANTIC_POSITION;
            else if (bmf_str_eq_cstr(semantic, "vertex_index")) member->semantic = BMF_SHADER_SEMANTIC_VERTEX_INDEX;
            else {
                // HLSL spellings get the language's word.
                static const struct { const char* hlsl; const char* bsl; } hints[] = {
                    { "SV_Position", "position" }, { "SV_POSITION", "position" }, { "SV_VertexID", "vertex_index" }, { "SV_Target", "target(0)" },
                    { "SV_Target0", "target(0)" }, { "SV_TARGET", "target(0)" },
                };
                const char* hint = 0;
                for (i32 h = 0; h < (i32)(sizeof hints / sizeof hints[0]); h++) if (bmf_str_eq_cstr(semantic, hints[h].hlsl)) hint = hints[h].bsl;
                if (!hint && semantic.len > 4 && bmf_memcmp(semantic.ptr, "ATTR", 4) == 0) hint = "attr(N)";
                if (hint)
                    bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_UNKNOWN, member->semantic_line, member->semantic_column, "unknown semantic '%S'; did you mean '%s'?", semantic, hint);
                else
                    bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_UNKNOWN, member->semantic_line, member->semantic_column,
                                        "unknown semantic '%S' (attr(N), position, vertex_index or target(N); varyings take none)", semantic);
                return;
            }
        }
        shader_expect(p, TOK_SEMI);
    }
    if (shader_failed(p)) return;
    if (st->member_count == 0) {
        const shader_token* t = shader_tok0(p);
        bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_SYNTAX, t->line, t->column, "struct '%S' has no members", st->name);
        return;
    }
    shader_expect(p, TOK_RBRACE);
    shader_expect(p, TOK_SEMI);
}

// const type name = value {, name = value};
static void shader_parse_global_const(shader_parser* p) {
    shader_next(&p->lx);
    bmf_shader_stmt* chain = shader_parse_declaration(p, 1);
    for (bmf_shader_stmt* s = chain; s && !shader_failed(p); s = s->next) {
        bmf_shader_var* v = s->var;
        v->kind = BMF_SHADER_VAR_CONST;
        if (!v->init) {
            bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_SYNTAX, v->line, v->column, "const '%S' needs a value", v->name);
            return;
        }
        if (p->module->const_count == BMF_SHADER_MAX_CONSTS) {
            bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_LIMIT, v->line, v->column, "more than %i global consts", (i32)BMF_SHADER_MAX_CONSTS);
            return;
        }
        p->module->const_count++;
        bmf_shader_decl* d = shader_new_decl(p, BMF_SHADER_DECL_CONST);
        d->var = v;
        shader_add_decl(p, d);
    }
}

// uniform(N) name { type name; ... };
static void shader_parse_uniform(shader_parser* p) {
    shader_next(&p->lx);
    bmf_shader_uniform_block* block = (bmf_shader_uniform_block*)bmf_arena_push_zero(p->arena, (i64)sizeof *block, 8);
    block->slot = shader_parse_slot(p);
    if (!shader_parse_name(p, &block->name, &block->line, &block->column, "the uniform block's name")) return;
    bmf_shader_decl* d = shader_new_decl(p, BMF_SHADER_DECL_UNIFORM);
    d->uniform = block;
    shader_add_decl(p, d);
    if (!shader_expect(p, TOK_LBRACE)) return;
    while (!shader_failed(p) && !shader_at(p, TOK_RBRACE)) {
        const shader_token* t = shader_tok0(p);
        if (block->member_count == BMF_SHADER_MAX_MEMBERS) {
            bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_LIMIT, t->line, t->column, "more than %i members in uniform block '%S'", (i32)BMF_SHADER_MAX_MEMBERS, block->name);
            return;
        }
        bmf_shader_var* v = shader_new_var(p, BMF_SHADER_VAR_UNIFORM);
        v->slot = block->slot;
        if (!shader_parse_type(p, &v->type, &v->type_name, &v->type_line, &v->type_column)) return;
        if (!shader_parse_name(p, &v->name, &v->line, &v->column, "a member name")) return;
        shader_expect(p, TOK_SEMI);
        block->members[block->member_count++] = v;
    }
    if (shader_failed(p)) return;
    if (block->member_count == 0) {
        const shader_token* t = shader_tok0(p);
        bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_SYNTAX, t->line, t->column, "uniform block '%S' has no members", block->name);
        return;
    }
    shader_expect(p, TOK_RBRACE);
    shader_expect(p, TOK_SEMI);
}

// texture2d(N) name;   sampler(N) name;
static void shader_parse_resource(shader_parser* p, b32 texture) {
    shader_next(&p->lx);
    bmf_shader_var* v = shader_new_var(p, texture ? BMF_SHADER_VAR_TEXTURE : BMF_SHADER_VAR_SAMPLER);
    v->slot = shader_parse_slot(p);
    if (!shader_parse_name(p, &v->name, &v->line, &v->column, texture ? "the texture's name" : "the sampler's name")) return;
    shader_expect(p, TOK_SEMI);
    bmf_shader_decl* d = shader_new_decl(p, texture ? BMF_SHADER_DECL_TEXTURE : BMF_SHADER_DECL_SAMPLER);
    d->var = v;
    shader_add_decl(p, d);
}

// [vertex | fragment] type name(type name, ...) { ... }
static void shader_parse_function(shader_parser* p) {
    bmf_shader_module* m = p->module;
    u8 stage = BMF_SHADER_STAGE_NONE;
    if (shader_accept(p, TOK_VERTEX)) stage = BMF_SHADER_STAGE_VERTEX;
    else if (shader_accept(p, TOK_FRAGMENT)) stage = BMF_SHADER_STAGE_FRAGMENT;
    bmf_shader_function* f = (bmf_shader_function*)bmf_arena_push_zero(p->arena, (i64)sizeof *f, 8);
    f->stage = stage;
    if (!shader_parse_type(p, &f->return_type, &f->return_type_name, &f->return_type_line, &f->return_type_column)) return;
    if (!shader_parse_name(p, &f->name, &f->line, &f->column, "a function name")) return;
    if (shader_at(p, TOK_SEMI) || shader_at(p, TOK_ASSIGN)) {
        bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_SYNTAX, f->line, f->column, "no global variables: use 'const' or a uniform block");
        return;
    }
    if (m->function_count == BMF_SHADER_MAX_FUNCTIONS) {
        bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_LIMIT, f->line, f->column, "more than %i functions", (i32)BMF_SHADER_MAX_FUNCTIONS);
        return;
    }
    f->index = m->function_count;
    m->functions[m->function_count++] = f;
    bmf_shader_decl* d = shader_new_decl(p, BMF_SHADER_DECL_FUNCTION);
    d->function = f;
    shader_add_decl(p, d);
    if (!shader_expect(p, TOK_LPAREN)) return;
    if (!shader_at(p, TOK_RPAREN)) {
        for (;;) {
            if (shader_failed(p)) return;
            const shader_token* t = shader_tok0(p);
            if (f->param_count == BMF_SHADER_MAX_PARAMS) {
                bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_LIMIT, t->line, t->column, "more than %i parameters", (i32)BMF_SHADER_MAX_PARAMS);
                return;
            }
            bmf_shader_var* v = shader_new_var(p, BMF_SHADER_VAR_PARAM);
            if (!shader_parse_type(p, &v->type, &v->type_name, &v->type_line, &v->type_column)) return;
            if (!shader_parse_name(p, &v->name, &v->line, &v->column, "a parameter name")) return;
            if (shader_at(p, TOK_COLON)) {
                const shader_token* c = shader_tok0(p);
                bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_INTERFACE, c->line, c->column, "parameters take no semantic: put it on a member of the input struct");
                return;
            }
            f->params[f->param_count++] = v;
            if (!shader_accept(p, TOK_COMMA)) break;
        }
    }
    shader_expect(p, TOK_RPAREN);
    if (shader_failed(p)) return;
    if (shader_at(p, TOK_COLON)) {
        const shader_token* c = shader_tok0(p);
        bmf_shader_error_at(p->diag, BMF_SHADER_ERROR_INTERFACE, c->line, c->column, "functions take no semantic: return a struct whose member has target(0)");
        return;
    }
    if (!shader_at(p, TOK_LBRACE)) { shader_error_expected(p, "'{' (the function body)"); return; }
    f->body = shader_parse_block(p);
}

bmf_shader_module* bmf_shader_parse(const char* path, const u8* source, i32 length, bmf_arena* arena, bmf_shader_diag* diag) {
    diag->path = path;
    if (length > BMF_SHADER_MAX_SOURCE) {
        bmf_shader_error_at(diag, BMF_SHADER_ERROR_LIMIT, 1, 1, "source larger than %i bytes", (i32)BMF_SHADER_MAX_SOURCE);
        return 0;
    }
    shader_parser parser;
    shader_parser* p = &parser;
    bmf_memset(p, 0, sizeof *p);
    shader_lex_init(&p->lx, source, length, diag);
    p->arena = arena;
    p->diag = diag;
    p->module = (bmf_shader_module*)bmf_arena_push_zero(arena, (i64)sizeof(bmf_shader_module), 8);
    p->module->path = path;
    while (!shader_failed(p) && !shader_at(p, TOK_EOF)) {
        const shader_token* t = shader_tok0(p);
        switch (t->kind) {
        case TOK_STRUCT: shader_parse_struct(p); break;
        case TOK_CONST: shader_parse_global_const(p); break;
        case TOK_UNIFORM: shader_parse_uniform(p); break;
        case TOK_TEXTURE2D: shader_parse_resource(p, 1); break;
        case TOK_SAMPLER: shader_parse_resource(p, 0); break;
        case TOK_VERTEX: case TOK_FRAGMENT: case TOK_TYPE: case TOK_IDENT: shader_parse_function(p); break;
        default: shader_error_expected(p, "a declaration (struct, const, uniform, texture2d, sampler or a function)"); break;
        }
    }
    if (shader_failed(p)) return 0;
    const shader_token* end = shader_tok0(p);
    p->module->end_line = end->line;
    p->module->end_column = end->column;
    return p->module;
}
