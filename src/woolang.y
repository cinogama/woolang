/*
 * Woolang LALR(1) grammar, processed by byacc (public domain).
 *
 * Regenerate with:
 *     cmake -S . -B <build-dir> -DWO_REGENERATE_PARSER=ON
 *     cmake --build <build-dir> --target regenerate_parser
 * (the switch defaults to OFF; the committed parser is used otherwise), or
 * directly (from src/):
 *     byacc -l -v -H woolang.tab.h -b woolang -o woolang.tab.inc woolang.y
 *
 * The generated woolang.tab.inc is compiled through woolang.tab.cpp, which
 * includes it inside namespace wo::parser; yylex/yyerror are declared in
 * wo_lang_parser.hpp.
 *
 * Terminals are declared with explicit values `lex_type + 300`; optional
 * constructs use empty rules.
 *
 * Known LALR boundary changes:
 *   - An empty `{}` in *statement* position is parsed as an empty block;
 *     write `({})` when a bare empty map expression is intended.
 *   - A tuple type's trailing comma after a variadic item, `(T, ...,)`, is no
 *     longer accepted; `(T,)` and `(T, ...)` still are.
 */
%{
#include "wo_lang_ast_builder.hpp"

#define YYSTYPE ::wo::parser::value

/* Every action yields its result through one of:
 *
 *   REDUCE(build call)  The arguments of the call are typed views of the
 *                       right-hand side (`$n.as<T>()`, `$n.maybe<T>()`,
 *                       `items<T>($n)`, ...); the node the call returns is
 *                       located at the span of the rule.
 *   PASS($n)            The rule yields RHS symbol n as it is; in a rule with
 *                       more than one symbol a node takes the whole rule.
 *   KEEP($n)            The same, but the symbol keeps the span it has.
 *   ABSENT              The rule yields nothing: an optional construct that
 *                       was not written, or one that only reported an error.
 *
 * The right-hand side is the `yym` values that end at the top of the parser's
 * value stack. They are handed over in place rather than collected into a
 * container: the collected copy put over 100 KB in yyparse's frame in a debug
 * build, which every level of a nested `import` used to multiply. The build
 * call sits in a lambda because it must not be evaluated once an earlier
 * build has failed, when the slots hold nothing left to view. */
#define REDUCE(EXPR) (::wo::parser::reduce(*ctx, yystack.l_mark + 1 - yym, yym, [&]() { return (EXPR); }))
#define PASS(SLOT)   REDUCE(::wo::parser::passed { SLOT })
#define KEEP(SLOT)   REDUCE(::wo::parser::kept { SLOT })
#define ABSENT       REDUCE(::wo::parser::no_node {})

/* Nested parses for `import`. build_import leaves the imported source's lexer
 * in ctx->pending_import; between two parser steps the running parse's state,
 * which is yyparse's locals, is swapped out for a fresh one over that source,
 * and swapped back in when it ends. The two are enter_nested_parse and
 * leave_nested_parse, defined after the generated parser in woolang.tab.cpp. */
#define YYNEST_LOOP_HOOK                                                       \
    if (ctx->pending_import.has_value())                                       \
    {                                                                          \
        ctx = ::wo::parser::enter_nested_parse(                                \
            ctx, &yystack, &yychar, &yylval, &yyerrflag, &yynerrs);            \
        memset(&yyval, 0, sizeof(yyval));                                      \
        YYINITSTACK();                                                         \
    }

#define YYNEST_ACCEPT_HOOK                                                     \
    if (::wo::parser::leave_nested_parse(                                      \
            ctx, &yystack, &yychar, &yylval, &yyerrflag, &yynerrs,             \
            &yystate, false))                                                  \
        goto yyloop;

#define YYNEST_ABORT_HOOK                                                      \
    if (::wo::parser::leave_nested_parse(                                      \
            ctx, &yystack, &yychar, &yylval, &yyerrflag, &yynerrs,             \
            &yystate, true))                                                   \
        goto yyloop;
%}

%pure-parser
%parse-param { ::wo::parser::context *ctx }
%lex-param { ::wo::parser::context *ctx }
%start PROGRAM_AUGMENTED

/* Binding an `else` to the nearest `if` (the old grammar encoded this with
 * a lower-priority placeholder token; yacc expresses it with precedence). */
%nonassoc LOWER_THAN_ELSE
%nonassoc LOWER_THAN_RIGHT_CURLY
%nonassoc LOWER_THAN_LEFT_BRACKETS
%nonassoc LOWER_THAN_LESS
%nonassoc T_l_else
%nonassoc T_l_right_curly_braces
%nonassoc T_l_left_brackets
%nonassoc T_l_less

%expect 0

/* 99 terminals used by the grammar; values = lex_type + 300. */
%token T_l_add 313
%token T_l_add_assign 319
%token T_l_alias 358
%token T_l_as 359
%token T_l_assign 318
%token T_l_at 360
%token T_l_bind_monad 351
%token T_l_break 361
%token T_l_comma 312
%token T_l_continue 362
%token T_l_defer 363
%token T_l_direct 348
%token T_l_div 316
%token T_l_div_assign 322
%token T_l_do 364
%token T_l_double_index_point 344
%token T_l_else 365
%token T_l_enum 366
%token T_l_equal 330
%token T_l_export 367
%token T_l_extern 368
%token T_l_false 369
%token T_l_for 370
%token T_l_format_string 309
%token T_l_format_string_begin 308
%token T_l_format_string_end 310
%token T_l_func 371
%token T_l_function_result 350
%token T_l_identifier 301
%token T_l_if 372
%token T_l_immut 373
%token T_l_import 374
%token T_l_index_begin 346
%token T_l_index_end 347
%token T_l_index_point 343
%token T_l_internal 375
%token T_l_inv_direct 349
%token T_l_is 376
%token T_l_lambda 377
%token T_l_land 336
%token T_l_larg 335
%token T_l_larg_or_equal 332
%token T_l_left_brackets 353
%token T_l_left_curly_braces 355
%token T_l_less 334
%token T_l_less_or_equal 333
%token T_l_let 378
%token T_l_literal_char 307
%token T_l_literal_handle 303
%token T_l_literal_integer 302
%token T_l_literal_raw_string 306
%token T_l_literal_real 304
%token T_l_literal_string 305
%token T_l_lnot 339
%token T_l_local 379
%token T_l_lor 337
%token T_l_macro 401
%token T_l_map_monad 352
%token T_l_match 380
%token T_l_mod 317
%token T_l_mod_assign 323
%token T_l_mul 315
%token T_l_mul_assign 321
%token T_l_mut 381
%token T_l_namespace 382
%token T_l_nil 383
%token T_l_not_equal 331
%token T_l_operator 384
%token T_l_or 338
%token T_l_pub 385
%token T_l_question 357
%token T_l_raw 386
%token T_l_return 387
%token T_l_right_brackets 354
%token T_l_right_curly_braces 356
%token T_l_scopeing 340
%token T_l_semicolon 311
%token T_l_static 388
%token T_l_struct 389
%token T_l_sub 314
%token T_l_sub_assign 320
%token T_l_template_using_begin 341
%token T_l_true 390
%token T_l_type 391
%token T_l_typeid 392
%token T_l_typemark 342
%token T_l_typeof 393
%token T_l_union 394
%token T_l_unknown_token 402
%token T_l_using 395
%token T_l_value_add_assign 325
%token T_l_value_assign 324
%token T_l_value_div_assign 328
%token T_l_value_mod_assign 329
%token T_l_value_mul_assign 327
%token T_l_value_sub_assign 326
%token T_l_variadic_sign 345
%token T_l_where 396
%token T_l_while 397

%%

PROGRAM_AUGMENTED
    : PROGRAM
        {
            ctx->result = $1;
            ctx->result_valid = true;
        }
    ;

PROGRAM
    : /* empty */
        {
            $$ = ABSENT;
            ctx->source_is_empty = true;
        }
    | USELESS_TOKEN
        {
            $$ = PASS($1);
        }
    | PARAGRAPH
        {
            $$ = PASS($1);
        }
    | EXPRESSION
        {
            $$ = REDUCE(ast::build_echo_for_repl($1.as<ast::AstValueBase>()));
        }
    ;

PARAGRAPH
    : SENTENCE_LIST
        {
            $$ = PASS($1);
        }
    ;

SENTENCE_LIST
    : SENTENCE_LIST SENTENCE
        {
            $$ = REDUCE(appended<ast::AstBase>($1, $2));
        }
    | SENTENCE
        {
            $$ = REDUCE(list_of<ast::AstBase>($1));
        }
    ;

SENTENCE
    : T_l_defer BLOCKED_SENTENCE
        {
            $$ = REDUCE(ast::build_defer($2.as<ast::AstScope>()));
        }
    | IMPORT_SENTENCE T_l_semicolon
        {
            $$ = PASS($1);
        }
    | DECL_ATTRIBUTE T_l_using SCOPED_LIST_NORMAL T_l_semicolon
        {
            $$ = REDUCE(ast::build_using_namespace(ctx->lex, items<ast::AstToken>($3)));
        }
    | DECL_TYPE SENTENCE_BLOCK_MAY_SEMICOLON
        {
            $$ = REDUCE(ast::build_type_declaration(
                $1.as<ast::AstTypeDeclare>(), ast::type_block($2)));
        }
    | DECL_ATTRIBUTE T_l_alias IDENTIFIER DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY T_l_typemark TYPE T_l_semicolon
        {
            $$ = REDUCE(ast::build_alias_type(
                $1.maybe<ast::AstDeclareAttribue>(), $3.identifier(),
                maybe_items<ast::AstTemplateParam>($4), $6.as<ast::AstTypeHolder>()));
        }
    | DECL_ATTRIBUTE T_l_alias IDENTIFIER DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY T_l_assign SCOPED_IDENTIFIER_FOR_VAL T_l_semicolon
        {
            $$ = REDUCE(ast::build_alias_value(
                $1.maybe<ast::AstDeclareAttribue>(), $3.identifier(),
                maybe_items<ast::AstTemplateParam>($4), $6.as<ast::AstIdentifier>()));
        }
    | DECL_ENUM
        {
            $$ = PASS($1);
        }
    | DECL_NAMESPACE
        {
            $$ = PASS($1);
        }
    | SENTENCE_BLOCK
        {
            $$ = PASS($1);
        }
    | T_l_semicolon
        {
            $$ = REDUCE(ast::empty_statement());
        }
    | FUNC_DEFINE_WITH_NAME
        {
            $$ = PASS($1);
        }
    | MAY_LABELED_LOOP
        {
            $$ = PASS($1);
        }
    | T_l_break T_l_semicolon
        {
            $$ = REDUCE(ast::build_break(std::nullopt));
        }
    | T_l_continue T_l_semicolon
        {
            $$ = REDUCE(ast::build_continue(std::nullopt));
        }
    | T_l_break IDENTIFIER T_l_semicolon
        {
            $$ = REDUCE(ast::build_break($2.identifier()));
        }
    | T_l_continue IDENTIFIER T_l_semicolon
        {
            $$ = REDUCE(ast::build_continue($2.identifier()));
        }
    | IF
        {
            $$ = PASS($1);
        }
    | VAR_DEFINE_LET_SENTENCE T_l_semicolon
        {
            $$ = PASS($1);
        }
    | T_l_return EXPRESSION T_l_semicolon
        {
            $$ = REDUCE(ast::build_return($2.as<ast::AstValueBase>()));
        }
    | T_l_return T_l_semicolon
        {
            $$ = REDUCE(ast::build_return(std::nullopt));
        }
    | EXPRESSION T_l_semicolon
        {
            $$ = KEEP($1);
        }
    | DECL_UNION
        {
            $$ = PASS($1);
        }
    | MATCH_BLOCK
        {
            $$ = PASS($1);
        }
    | error T_l_semicolon
        {
            /* statement-level recovery: the bad statement is dropped */
            $$ = REDUCE(ast::empty_statement());
        }
    ;

IMPORT_SENTENCE
    : T_l_import SCOPED_LIST_NORMAL
        {
            $$ = REDUCE(ast::build_import(*ctx, $2.as<ast::AstList>(), false));
        }
    | T_l_export T_l_import SCOPED_LIST_NORMAL
        {
            $$ = REDUCE(ast::build_import(*ctx, $3.as<ast::AstList>(), true));
        }
    ;

DECL_TYPE
    : DECL_ATTRIBUTE T_l_type IDENTIFIER DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY T_l_typemark ACCESS_MODIFIER_MAY_EMPTY TYPE
        {
            $$ = REDUCE(ast::build_type_declare(
                $1.maybe<ast::AstDeclareAttribue>(), $3.identifier(),
                maybe_items<ast::AstTemplateParam>($4), ast::access_modifier($6),
                $7.as<ast::AstTypeHolder>()));
        }
    ;

SENTENCE_BLOCK_MAY_SEMICOLON
    : T_l_semicolon
        {
            $$ = ABSENT;
        }
    | SENTENCE_BLOCK
        {
            $$ = PASS($1);
        }
    ;

DECL_ENUM
    : DECL_ATTRIBUTE T_l_enum ACCESS_MODIFIER_MAY_EMPTY AST_TOKEN_IDENTIFER T_l_left_curly_braces ENUM_ITEMS T_l_right_curly_braces
        {
            $$ = REDUCE(ast::build_enum_declare(
                $1.maybe<ast::AstDeclareAttribue>(), ast::access_modifier($3),
                $4.as<ast::AstToken>(), items<ast::AstEnumItem>($6)));
        }
    ;

ENUM_ITEMS
    : ENUM_ITEM_LIST COMMA_MAY_EMPTY
        {
            $$ = PASS($1);
        }
    ;

ENUM_ITEM_LIST
    : ENUM_ITEM
        {
            $$ = REDUCE(list_of<ast::AstEnumItem>($1));
        }
    | ENUM_ITEM_LIST T_l_comma ENUM_ITEM
        {
            $$ = REDUCE(appended<ast::AstEnumItem>($1, $3));
        }
    ;

ENUM_ITEM
    : ACCESS_MODIFIER_MAY_EMPTY IDENTIFIER
        {
            $$ = REDUCE(ast::build_enum_item(
                ast::access_modifier($1), $2.identifier(), std::nullopt));
        }
    | ACCESS_MODIFIER_MAY_EMPTY IDENTIFIER T_l_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_enum_item(
                ast::access_modifier($1), $2.identifier(), $4.as<ast::AstValueBase>()));
        }
    ;

DECL_NAMESPACE
    : T_l_namespace SPACE_NAME_LIST SENTENCE_BLOCK
        {
            $$ = REDUCE(ast::build_namespace(ast::names($2), ast::block_content($3)));
        }
    ;

SPACE_NAME_LIST
    : SPACE_NAME
        {
            $$ = REDUCE(list_of<ast::AstToken>($1));
        }
    | SPACE_NAME_LIST T_l_scopeing SPACE_NAME
        {
            $$ = REDUCE(appended<ast::AstToken>($1, $3));
        }
    ;

SPACE_NAME
    : IDENTIFIER
        {
            $$ = REDUCE(ast::written_name($1.identifier()));
        }
    ;

BLOCKED_SENTENCE
    : SENTENCE
        {
            $$ = REDUCE(ast::as_block($1.as()));
        }
    ;

SENTENCE_BLOCK
    : T_l_left_curly_braces PARAGRAPH T_l_right_curly_braces
        {
            $$ = REDUCE(ast::as_block($2.as()));
        }
    | T_l_left_curly_braces T_l_right_curly_braces
        {
            $$ = REDUCE(ast::empty_statement());
        }
    ;

DECL_ATTRIBUTE
    : DECL_ATTRIBUTE_ITEMS
        {
            $$ = PASS($1);
        }
    | /* empty */
        {
            $$ = ABSENT;
        }
    ;

DECL_ATTRIBUTE_ITEMS
    : DECL_ATTRIBUTE_ITEM
        {
            $$ = PASS($1);
        }
    | DECL_ATTRIBUTE_ITEMS DECL_ATTRIBUTE_ITEM
        {
            $$ = REDUCE(ast::merge_declare_attributes(
                ctx->lex, $1.as<ast::AstDeclareAttribue>(), $2.as<ast::AstDeclareAttribue>()));
        }
    ;

DECL_ATTRIBUTE_ITEM
    : LIFECYCLE_MODIFER
        {
            $$ = PASS($1);
        }
    | EXTERNAL_MODIFER
        {
            $$ = PASS($1);
        }
    | ACCESS_MODIFIER
        {
            $$ = PASS($1);
        }
    ;

LIFECYCLE_MODIFER
    : T_l_static
        {
            $$ = REDUCE(ast::build_declare_attribute(ast::AstDeclareAttribue::STATIC));
        }
    ;

EXTERNAL_MODIFER
    : T_l_extern
        {
            $$ = REDUCE(ast::build_declare_attribute(ast::AstDeclareAttribue::EXTERNAL));
        }
    ;

ACCESS_MODIFIER
    : T_l_pub
        {
            $$ = REDUCE(ast::build_declare_attribute(ast::AstDeclareAttribue::PUBLIC));
        }
    | T_l_internal
        {
            $$ = REDUCE(ast::build_declare_attribute(ast::AstDeclareAttribue::INTERNAL));
        }
    | T_l_local
        {
            $$ = REDUCE(ast::build_declare_attribute(ast::AstDeclareAttribue::LOCAL));
        }
    ;

WHERE_CONSTRAINT_WITH_SEMICOLON
    : WHERE_CONSTRAINT T_l_semicolon
        {
            $$ = PASS($1);
        }
    | /* empty */
        {
            $$ = ABSENT;
        }
    ;

WHERE_CONSTRAINT_MAY_EMPTY
    : WHERE_CONSTRAINT
        {
            $$ = PASS($1);
        }
    | /* empty */
        {
            $$ = ABSENT;
        }
    ;

WHERE_CONSTRAINT
    : T_l_where CONSTRAINT_LIST COMMA_MAY_EMPTY
        {
            $$ = REDUCE(ast::build_where_constraints(items<ast::AstValueBase>($2)));
        }
    ;

CONSTRAINT_LIST
    : EXPRESSION
        {
            $$ = REDUCE(list_of<ast::AstValueBase>($1));
        }
    | CONSTRAINT_LIST T_l_comma EXPRESSION
        {
            $$ = REDUCE(appended<ast::AstValueBase>($1, $3));
        }
    ;

FUNC_DEFINE_WITH_NAME
    : DECL_ATTRIBUTE T_l_func AST_TOKEN_IDENTIFER DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY T_l_left_brackets ARGDEFINE T_l_right_brackets RETURN_TYPE_DECLEAR_MAY_EMPTY WHERE_CONSTRAINT_WITH_SEMICOLON SENTENCE_BLOCK
        {
            $$ = REDUCE(ast::build_function_define(
                $1.maybe<ast::AstDeclareAttribue>(), $3.as<ast::AstToken>(),
                maybe_items<ast::AstTemplateParam>($4), ast::parameters(ctx->lex, $6),
                $8.maybe<ast::AstTypeHolder>(), $9.maybe<ast::AstWhereConstraints>(),
                $10.as()));
        }
    | DECL_ATTRIBUTE T_l_func T_l_operator OVERLOADINGABLE_OPERATOR DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY T_l_left_brackets ARGDEFINE T_l_right_brackets RETURN_TYPE_DECLEAR_MAY_EMPTY WHERE_CONSTRAINT_WITH_SEMICOLON SENTENCE_BLOCK
        {
            $$ = REDUCE(ast::build_function_define(
                $1.maybe<ast::AstDeclareAttribue>(), $4.as<ast::AstToken>(),
                maybe_items<ast::AstTemplateParam>($5), ast::parameters(ctx->lex, $7),
                $9.maybe<ast::AstTypeHolder>(), $10.maybe<ast::AstWhereConstraints>(),
                $11.as()));
        }
    | EXTERN_FROM DECL_ATTRIBUTE T_l_func AST_TOKEN_IDENTIFER DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY T_l_left_brackets ARGDEFINE T_l_right_brackets RETURN_TYPE_DECLEAR WHERE_CONSTRAINT_MAY_EMPTY T_l_semicolon
        {
            $$ = REDUCE(ast::build_extern_function(
                $1.as<ast::AstExternInformation>(), $2.maybe<ast::AstDeclareAttribue>(),
                $4.as<ast::AstToken>(), maybe_items<ast::AstTemplateParam>($5),
                ast::parameters(ctx->lex, $7), $9.as<ast::AstTypeHolder>(),
                $10.maybe<ast::AstWhereConstraints>()));
        }
    | EXTERN_FROM DECL_ATTRIBUTE T_l_func T_l_operator OVERLOADINGABLE_OPERATOR DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY T_l_left_brackets ARGDEFINE T_l_right_brackets RETURN_TYPE_DECLEAR WHERE_CONSTRAINT_MAY_EMPTY T_l_semicolon
        {
            $$ = REDUCE(ast::build_extern_function(
                $1.as<ast::AstExternInformation>(), $2.maybe<ast::AstDeclareAttribue>(),
                $5.as<ast::AstToken>(), maybe_items<ast::AstTemplateParam>($6),
                ast::parameters(ctx->lex, $8), $10.as<ast::AstTypeHolder>(),
                $11.maybe<ast::AstWhereConstraints>()));
        }
    ;

OVERLOADINGABLE_OPERATOR
    : T_l_add
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_ADD)));
        }
    | T_l_sub
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_SUB)));
        }
    | T_l_mul
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_MUL)));
        }
    | T_l_div
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_DIV)));
        }
    | T_l_mod
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_MOD)));
        }
    | T_l_less
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_LESS)));
        }
    | T_l_larg
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_GREAT)));
        }
    | T_l_less_or_equal
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_LESSEQ)));
        }
    | T_l_larg_or_equal
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_GREATEQ)));
        }
    | T_l_equal
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_EQ)));
        }
    | T_l_not_equal
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_NEQ)));
        }
    | T_l_land
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_LAND)));
        }
    | T_l_lor
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_LOR)));
        }
    | T_l_index_begin T_l_index_end
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_INDEX)));
        }
    | T_l_as
        {
            $$ = REDUCE(ast::written_name(WO_PSTR(operator_AS)));
        }
    ;

EXTERN_FROM
    : T_l_extern T_l_left_brackets EXPRESSION T_l_comma EXPRESSION T_l_right_brackets
        {
            $$ = REDUCE(ast::build_extern_information(
                $5.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | T_l_extern T_l_left_brackets EXPRESSION T_l_right_brackets
        {
            $$ = REDUCE(ast::build_extern_information($3.as<ast::AstValueBase>(), std::nullopt));
        }
    ;

MAY_LABELED_LOOP
    : IDENTIFIER T_l_at LOOP
        {
            $$ = REDUCE(ast::build_labeled($1.identifier(), $3.as()));
        }
    | LOOP
        {
            $$ = PASS($1);
        }
    ;

LOOP
    : WHILE
        {
            $$ = PASS($1);
        }
    | FORLOOP
        {
            $$ = PASS($1);
        }
    | FOREACH
        {
            $$ = PASS($1);
        }
    ;

WHILE
    : T_l_while T_l_left_brackets EXPRESSION T_l_right_brackets BLOCKED_SENTENCE
        {
            $$ = REDUCE(ast::build_while($3.as<ast::AstValueBase>(), $5.as<ast::AstScope>()));
        }
    ;

VAR_DEFINE_WITH_SEMICOLON
    : VAR_DEFINE_LET_SENTENCE T_l_semicolon
        {
            $$ = PASS($1);
        }
    ;

FORLOOP
    : T_l_for T_l_left_brackets VAR_DEFINE_WITH_SEMICOLON MAY_EMPTY_EXPRESSION T_l_semicolon MAY_EMPTY_EXPRESSION T_l_right_brackets BLOCKED_SENTENCE
        {
            $$ = REDUCE(ast::build_for(
                $3.as<ast::AstVariableDefines>(), $4.maybe<ast::AstValueBase>(),
                $6.maybe<ast::AstValueBase>(), $8.as<ast::AstScope>()));
        }
    | T_l_for T_l_left_brackets MAY_EMPTY_EXPRESSION T_l_semicolon MAY_EMPTY_EXPRESSION T_l_semicolon MAY_EMPTY_EXPRESSION T_l_right_brackets BLOCKED_SENTENCE
        {
            $$ = REDUCE(ast::build_for(
                $3.maybe<ast::AstValueBase>(), $5.maybe<ast::AstValueBase>(),
                $7.maybe<ast::AstValueBase>(), $9.as<ast::AstScope>()));
        }
    ;

MAY_EMPTY_EXPRESSION
    : EXPRESSION
        {
            $$ = PASS($1);
        }
    | /* empty */
        {
            $$ = ABSENT;
        }
    ;

FOREACH
    : T_l_for T_l_left_brackets DECL_ATTRIBUTE T_l_let DEFINE_PATTERN T_l_typemark EXPRESSION T_l_right_brackets BLOCKED_SENTENCE
        {
            $$ = REDUCE(ast::build_foreach(
                $5.as<ast::AstPatternBase>(), $7.as<ast::AstValueBase>(), $9.as<ast::AstScope>()));
        }
    ;

IF
    : T_l_if T_l_left_brackets EXPRESSION T_l_right_brackets BLOCKED_SENTENCE ELSE
        {
            $$ = REDUCE(ast::build_if($3.as<ast::AstValueBase>(), $5.as(), $6.maybe()));
        }
    ;

ELSE
    : /* empty */ %prec LOWER_THAN_ELSE
        {
            $$ = ABSENT;
        }
    | T_l_else BLOCKED_SENTENCE
        {
            $$ = PASS($2);
        }
    ;

VAR_DEFINE_LET_SENTENCE
    : DECL_ATTRIBUTE T_l_let VARDEFINES
        {
            $$ = REDUCE(ast::build_variable_defines(
                $1.maybe<ast::AstDeclareAttribue>(), items<ast::AstVariableDefineItem>($3)));
        }
    ;

VARDEFINES
    : VARDEFINE
        {
            $$ = REDUCE(list_of<ast::AstVariableDefineItem>($1));
        }
    | VARDEFINES T_l_comma VARDEFINE
        {
            $$ = REDUCE(appended<ast::AstVariableDefineItem>($1, $3));
        }
    ;

VARDEFINE
    : DEFINE_PATTERN_MAY_TEMPLATE T_l_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_variable_define(
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

DEFINE_PATTERN_MAY_TEMPLATE
    : DEFINE_PATTERN
        {
            $$ = PASS($1);
        }
    | DEFINE_PATTERN_WITH_TEMPLATE
        {
            $$ = PASS($1);
        }
    ;

EXPRESSION
    : T_l_do EXPRESSION
        {
            $$ = REDUCE(ast::build_do_as_void($2.as<ast::AstValueBase>()));
        }
    | T_l_mut EXPRESSION
        {
            $$ = REDUCE(ast::build_mark_mutable($2.as<ast::AstValueBase>()));
        }
    | T_l_immut EXPRESSION
        {
            $$ = REDUCE(ast::build_mark_immutable($2.as<ast::AstValueBase>()));
        }
    | ASSIGNMENT
        {
            $$ = PASS($1);
        }
    | LOGICAL_OR
        {
            $$ = PASS($1);
        }
    | LOGICAL_OR T_l_question EXPRESSION T_l_or EXPRESSION
        {
            $$ = REDUCE(ast::build_conditional(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>(), $5.as<ast::AstValueBase>()));
        }
    | ARGUMENT_EXPAND
        {
            $$ = PASS($1);
        }
    ;

ASSIGNMENT
    : ASSIGNED_PATTERN T_l_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::ASSIGN, false,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_add_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::ADD_ASSIGN, false,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_sub_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::SUBSTRACT_ASSIGN, false,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_mul_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::MULTIPLY_ASSIGN, false,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_div_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::DIVIDE_ASSIGN, false,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_mod_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::MODULO_ASSIGN, false,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_value_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::ASSIGN, true,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_value_add_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::ADD_ASSIGN, true,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_value_sub_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::SUBSTRACT_ASSIGN, true,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_value_mul_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::MULTIPLY_ASSIGN, true,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_value_div_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::DIVIDE_ASSIGN, true,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    | ASSIGNED_PATTERN T_l_value_mod_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_assign(
                ast::AstValueAssign::MODULO_ASSIGN, true,
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

ASSIGNED_PATTERN
    : LEFT
        {
            $$ = REDUCE(ast::build_assign_pattern($1.as<ast::AstValueBase>()));
        }
    ;

FACTOR
    : FUNC_DEFINE
        {
            $$ = PASS($1);
        }
    | LEFT
        {
            $$ = PASS($1);
        }
    | T_l_left_brackets EXPRESSION T_l_right_brackets
        {
            $$ = PASS($2);
        }
    | UNIT
        {
            $$ = PASS($1);
        }
    | FUNCTION_CALL
        {
            $$ = PASS($1);
        }
    | FACTOR_TYPE_CASTING T_l_bind_monad CALLABLE_LEFT
        {
            $$ = REDUCE(ast::build_bind_monad(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | FACTOR_TYPE_CASTING T_l_bind_monad CALLABLE_RIGHT_WITH_BRACKET
        {
            $$ = REDUCE(ast::build_bind_monad(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | FACTOR_TYPE_CASTING T_l_bind_monad FUNC_DEFINE
        {
            $$ = REDUCE(ast::build_bind_monad(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | FACTOR_TYPE_CASTING T_l_map_monad CALLABLE_LEFT
        {
            $$ = REDUCE(ast::build_map_monad(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | FACTOR_TYPE_CASTING T_l_map_monad CALLABLE_RIGHT_WITH_BRACKET
        {
            $$ = REDUCE(ast::build_map_monad(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | FACTOR_TYPE_CASTING T_l_map_monad FUNC_DEFINE
        {
            $$ = REDUCE(ast::build_map_monad(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

FUNC_DEFINE
    : DECL_ATTRIBUTE T_l_func DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY T_l_left_brackets ARGDEFINE T_l_right_brackets RETURN_TYPE_DECLEAR_MAY_EMPTY WHERE_CONSTRAINT_WITH_SEMICOLON SENTENCE_BLOCK
        {
            $$ = REDUCE(ast::build_lambda(
                maybe_items<ast::AstTemplateParam>($3), ast::parameters(ctx->lex, $5),
                $7.maybe<ast::AstTypeHolder>(), $8.maybe<ast::AstWhereConstraints>(),
                $9.as()));
        }
    | T_l_lambda DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY ARGDEFINE T_l_assign RETURN_EXPR_BLOCK_IN_LAMBDA WHERE_DECL_FOR_LAMBDA T_l_semicolon
        {
            $$ = REDUCE(ast::build_expression_lambda(
                maybe_items<ast::AstTemplateParam>($2), ast::parameters(ctx->lex, $3),
                $5.as<ast::AstScope>(), $6.maybe<ast::AstVariableDefines>()));
        }
    ;

WHERE_DECL_FOR_LAMBDA
    : /* empty */
        {
            $$ = ABSENT;
        }
    | T_l_where VARDEFINES
        {
            $$ = REDUCE(ast::build_reversed_variable_defines(
                items<ast::AstVariableDefineItem>($2)));
        }
    ;

RETURN_EXPR_BLOCK_IN_LAMBDA
    : RETURN_EXPR_IN_LAMBDA
        {
            $$ = REDUCE(ast::as_block($1.as()));
        }
    ;

RETURN_EXPR_IN_LAMBDA
    : EXPRESSION
        {
            $$ = REDUCE(ast::build_return($1.as<ast::AstValueBase>()));
        }
    ;

RETURN_TYPE_DECLEAR_MAY_EMPTY
    : /* empty */
        {
            $$ = ABSENT;
        }
    | RETURN_TYPE_DECLEAR
        {
            $$ = PASS($1);
        }
    ;

RETURN_TYPE_DECLEAR
    : T_l_function_result TYPE
        {
            $$ = KEEP($2);
        }
    ;

TYPE_DECLEAR
    : T_l_typemark TYPE
        {
            $$ = KEEP($2);
        }
    ;

TYPE
    : ORIGIN_TYPE
        {
            $$ = PASS($1);
        }
    | T_l_mut ORIGIN_TYPE
        {
            $$ = REDUCE(ast::mark_mutable_type($2.as<ast::AstTypeHolder>()));
        }
    | T_l_immut ORIGIN_TYPE
        {
            $$ = REDUCE(ast::mark_immutable_type($2.as<ast::AstTypeHolder>()));
        }
    ;

ORIGIN_TYPE
    : AST_TOKEN_NIL
        {
            $$ = REDUCE(ast::build_type_from_name($1.as<ast::AstIdentifier>()));
        }
    | TUPLE_TYPE_LIST T_l_function_result TYPE
        {
            $$ = REDUCE(ast::build_function_type(
                ctx->lex, $1.as<ast::AstList>(), $3.as<ast::AstTypeHolder>()));
        }
    | T_l_struct T_l_left_curly_braces STRUCT_MEMBER_DEFINES T_l_right_curly_braces
        {
            $$ = REDUCE(ast::build_struct_type(
                ctx->lex, items<ast::AstStructFieldDefine>($3)));
        }
    | STRUCTABLE_TYPE
        {
            $$ = PASS($1);
        }
    | TUPLE_TYPE_LIST
        {
            $$ = REDUCE(ast::build_tuple_type(ctx->lex, $1.as<ast::AstList>()));
        }
    ;

STRUCT_MEMBER_DEFINES
    : /* empty */
        {
            $$ = REDUCE(empty_list());
        }
    | STRUCT_MEMBERS_LIST COMMA_MAY_EMPTY
        {
            $$ = PASS($1);
        }
    ;

STRUCT_MEMBERS_LIST
    : STRUCT_MEMBER_PAIR
        {
            $$ = REDUCE(list_of<ast::AstStructFieldDefine>($1));
        }
    | STRUCT_MEMBERS_LIST T_l_comma STRUCT_MEMBER_PAIR
        {
            $$ = REDUCE(appended<ast::AstStructFieldDefine>($1, $3));
        }
    ;

STRUCT_MEMBER_PAIR
    : ACCESS_MODIFIER_MAY_EMPTY IDENTIFIER TYPE_DECLEAR
        {
            $$ = REDUCE(ast::build_struct_field(
                ast::access_modifier($1), $2.identifier(), $3.as<ast::AstTypeHolder>()));
        }
    ;

ACCESS_MODIFIER_MAY_EMPTY
    : ACCESS_MODIFIER
        {
            $$ = PASS($1);
        }
    | /* empty */
        {
            $$ = ABSENT;
        }
    ;

STRUCTABLE_TYPE
    : SCOPED_IDENTIFIER_FOR_TYPE
        {
            $$ = REDUCE(ast::build_type_from_name($1.as<ast::AstIdentifier>()));
        }
    | TYPEOF
        {
            $$ = PASS($1);
        }
    | UNDERLYING
        {
            $$ = PASS($1);
        }
    ;

STRUCTABLE_TYPE_FOR_CONSTRUCT
    : SCOPED_IDENTIFIER_FOR_VAL
        {
            $$ = REDUCE(ast::build_type_from_name($1.as<ast::AstIdentifier>()));
        }
    | TYPEOF
        {
            $$ = PASS($1);
        }
    | UNDERLYING
        {
            $$ = PASS($1);
        }
    ;

TYPEOF
    : T_l_typeof T_l_left_brackets EXPRESSION T_l_right_brackets
        {
            $$ = REDUCE(ast::build_typeof_type($3.as<ast::AstValueBase>()));
        }
    | T_l_typeof T_l_template_using_begin TYPE T_l_larg
        {
            $$ = PASS($3);
        }
    | T_l_typeof T_l_less TYPE T_l_larg
        {
            $$ = PASS($3);
        }
    ;

UNDERLYING
    : T_l_raw TYPE
        {
            $$ = REDUCE(ast::build_underlying_type($2.as<ast::AstTypeHolder>()));
        }
    ;

TUPLE_TYPE_LIST
    : T_l_left_brackets TUPLE_TYPE_LIST_ITEMS_MAY_EMPTY T_l_right_brackets
        {
            $$ = PASS($2);
        }
    ;

TUPLE_TYPE_LIST_ITEMS_MAY_EMPTY
    : TUPLE_TYPE_LIST_ITEMS
        {
            $$ = PASS($1);
        }
    | VARIADIC_MAY_EMPTY
        {
            $$ = REDUCE(list_of<ast::AstToken>($1));
        }
    ;

TUPLE_TYPE_LIST_ITEMS
    : TYPE
        {
            $$ = REDUCE(list_of<ast::AstBase>($1));
        }
    | TUPLE_TYPE_LIST_ITEMS T_l_comma TYPE
        {
            $$ = REDUCE(appended<ast::AstBase>($1, $3));
        }
    | TUPLE_TYPE_LIST_ITEMS T_l_comma VARIADIC_MAY_EMPTY
        {
            $$ = REDUCE(appended<ast::AstBase>($1, $3));
        }
    ;

VARIADIC_MAY_EMPTY
    : T_l_variadic_sign
        {
            $$ = REDUCE(ast::variadic_marker());
        }
    | /* empty */
        {
            $$ = ABSENT;
        }
    ;

ARGDEFINE
    : /* empty */
        {
            $$ = REDUCE(empty_list());
        }
    | ARGDEFINE_VAR_ITEM
        {
            $$ = REDUCE(list_of<ast::AstBase>($1));
        }
    | ARGDEFINE T_l_comma ARGDEFINE_VAR_ITEM
        {
            $$ = REDUCE(appended<ast::AstBase>($1, $3));
        }
    ;

ARGDEFINE_VAR_ITEM
    : DEFINE_PATTERN TYPE_DECL_MAY_EMPTY
        {
            $$ = REDUCE(ast::build_parameter(
                $1.as<ast::AstPatternBase>(), $2.maybe<ast::AstTypeHolder>()));
        }
    | T_l_variadic_sign
        {
            $$ = REDUCE(ast::variadic_marker());
        }
    ;

TYPE_DECL_MAY_EMPTY
    : TYPE_DECLEAR
        {
            $$ = PASS($1);
        }
    | /* empty */
        {
            $$ = ABSENT;
        }
    ;

LOGICAL_OR
    : LOGICAL_AND
        {
            $$ = PASS($1);
        }
    | LOGICAL_OR T_l_lor LOGICAL_AND
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::LOGICAL_OR,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

LOGICAL_AND
    : EQUATION
        {
            $$ = PASS($1);
        }
    | LOGICAL_AND T_l_land EQUATION
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::LOGICAL_AND,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

EQUATION
    : RELATION
        {
            $$ = PASS($1);
        }
    | EQUATION T_l_equal RELATION
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::EQUAL,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | EQUATION T_l_not_equal RELATION
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::NOT_EQUAL,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

RELATION
    : SUMMATION
        {
            $$ = PASS($1);
        }
    | RELATION T_l_larg SUMMATION
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::GREATER,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | RELATION T_l_less SUMMATION
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::LESS,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | RELATION T_l_less_or_equal SUMMATION
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::LESS_EQUAL,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | RELATION T_l_larg_or_equal SUMMATION
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::GREATER_EQUAL,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

SUMMATION
    : MULTIPLICATION
        {
            $$ = PASS($1);
        }
    | SUMMATION T_l_add MULTIPLICATION
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::ADD,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | SUMMATION T_l_sub MULTIPLICATION
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::SUBSTRACT,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

MULTIPLICATION
    : SINGLE_VALUE
        {
            $$ = PASS($1);
        }
    | MULTIPLICATION T_l_mul SINGLE_VALUE
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::MULTIPLY,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | MULTIPLICATION T_l_div SINGLE_VALUE
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::DIVIDE,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | MULTIPLICATION T_l_mod SINGLE_VALUE
        {
            $$ = REDUCE(ast::build_binary_operator(
                ast::AstValueBinaryOperator::MODULO,
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

SINGLE_VALUE
    : UNARIED_FACTOR
        {
            $$ = PASS($1);
        }
    ;

UNARIED_FACTOR
    : FACTOR_TYPE_CASTING
        {
            $$ = PASS($1);
        }
    | T_l_sub UNARIED_FACTOR
        {
            $$ = REDUCE(ast::build_unary_operator(
                ast::AstValueUnaryOperator::NEGATIVE, $2.as<ast::AstValueBase>()));
        }
    | T_l_lnot UNARIED_FACTOR
        {
            $$ = REDUCE(ast::build_unary_operator(
                ast::AstValueUnaryOperator::LOGICAL_NOT, $2.as<ast::AstValueBase>()));
        }
    | INV_FUNCTION_CALL
        {
            $$ = PASS($1);
        }
    ;

FACTOR_TYPE_CASTING
    : FACTOR_TYPE_CASTING AS_TYPE
        {
            $$ = REDUCE(ast::build_type_cast(
                $1.as<ast::AstValueBase>(), $2.as<ast::AstTypeHolder>()));
        }
    | FACTOR_TYPE_CASTING IS_TYPE
        {
            $$ = REDUCE(ast::build_type_check_is(
                $1.as<ast::AstValueBase>(), $2.as<ast::AstTypeHolder>()));
        }
    | FACTOR_TYPE_CASTING TYPE_DECLEAR
        {
            $$ = REDUCE(ast::build_type_check_assert(
                $1.as<ast::AstValueBase>(), $2.as<ast::AstTypeHolder>()));
        }
    | FACTOR
        {
            $$ = PASS($1);
        }
    ;

AS_TYPE
    : T_l_as TYPE
        {
            $$ = KEEP($2);
        }
    ;

IS_TYPE
    : T_l_is TYPE
        {
            $$ = KEEP($2);
        }
    ;

ARGUMENT_EXPAND
    : FACTOR_TYPE_CASTING T_l_variadic_sign
        {
            $$ = REDUCE(ast::build_unpack($1.as<ast::AstValueBase>()));
        }
    ;

UNIT
    : T_l_variadic_sign
        {
            $$ = REDUCE(ast::build_variadic_pack());
        }
    | T_l_literal_integer
        {
            $$ = REDUCE(ast::build_integer_literal($1.text()));
        }
    | T_l_literal_real
        {
            $$ = REDUCE(ast::build_real_literal($1.text()));
        }
    | T_l_literal_string
        {
            $$ = REDUCE(ast::build_string_literal($1.text()));
        }
    | T_l_literal_raw_string
        {
            $$ = REDUCE(ast::build_string_literal($1.text()));
        }
    | LITERAL_CHAR
        {
            $$ = PASS($1);
        }
    | T_l_literal_handle
        {
            $$ = REDUCE(ast::build_handle_literal($1.text()));
        }
    | T_l_nil
        {
            $$ = REDUCE(ast::build_nil_literal());
        }
    | T_l_true
        {
            $$ = REDUCE(ast::build_bool_literal(true));
        }
    | T_l_false
        {
            $$ = REDUCE(ast::build_bool_literal(false));
        }
    | T_l_typeid T_l_template_using_begin TYPE T_l_larg
        {
            $$ = REDUCE(ast::build_typeid_type($3.as<ast::AstTypeHolder>()));
        }
    | T_l_typeid T_l_less TYPE T_l_larg
        {
            $$ = REDUCE(ast::build_typeid_type($3.as<ast::AstTypeHolder>()));
        }
    | T_l_typeid T_l_left_brackets EXPRESSION T_l_right_brackets
        {
            $$ = REDUCE(ast::build_typeid_expression($3.as<ast::AstValueBase>()));
        }
    | FORMAT_STRING
        {
            $$ = PASS($1);
        }
    | CONSTANT_MAP
        {
            $$ = PASS($1);
        }
    | CONSTANT_ARRAY
        {
            $$ = PASS($1);
        }
    | CONSTANT_TUPLE
        {
            $$ = REDUCE(ast::build_tuple_literal(items<ast::AstValueBase>($1)));
        }
    | STRUCT_INSTANCE_BEGIN T_l_left_curly_braces STRUCT_MEMBER_INITS T_l_right_curly_braces
        {
            $$ = REDUCE(ast::build_struct_literal(
                ctx->lex, $1.maybe<ast::AstTypeHolder>(),
                items<ast::AstStructFieldValuePair>($3)));
        }
    ;

LITERAL_CHAR
    : T_l_literal_char
        {
            $$ = REDUCE(ast::build_char_literal($1.text()));
        }
    ;

FORMAT_STRING
    : LITERAL_FORMAT_STRING_BEGIN FORMAT_STRING_LIST LITERAL_FORMAT_STRING_END
        {
            $$ = REDUCE(ast::build_format_string(
                $1.as<ast::AstValueLiteral>(), $2.as<ast::AstValueBase>(), $3.as<ast::AstValueLiteral>()));
        }
    ;

FORMAT_STRING_LIST
    : EXPRESSION
        {
            $$ = REDUCE(ast::build_format_cast($1.as<ast::AstValueBase>()));
        }
    | FORMAT_STRING_LIST LITERAL_FORMAT_STRING EXPRESSION
        {
            $$ = REDUCE(ast::build_format_concat(
                $1.as<ast::AstValueBase>(), $2.as<ast::AstValueLiteral>(), $3.as<ast::AstValueBase>()));
        }
    ;

LITERAL_FORMAT_STRING_BEGIN
    : T_l_format_string_begin
        {
            $$ = REDUCE(ast::build_string_literal($1.text()));
        }
    ;

LITERAL_FORMAT_STRING
    : T_l_format_string
        {
            $$ = REDUCE(ast::build_string_literal($1.text()));
        }
    ;

LITERAL_FORMAT_STRING_END
    : T_l_format_string_end
        {
            $$ = REDUCE(ast::build_string_literal($1.text()));
        }
    ;

CONSTANT_ARRAY
    : T_l_index_begin CONSTANT_ARRAY_ITEMS T_l_index_end
        {
            $$ = REDUCE(ast::build_array_literal(items<ast::AstValueBase>($2), false));
        }
    | T_l_index_begin CONSTANT_ARRAY_ITEMS T_l_index_end T_l_mut
        {
            $$ = REDUCE(ast::build_array_literal(items<ast::AstValueBase>($2), true));
        }
    ;

CONSTANT_ARRAY_ITEMS
    : COMMA_EXPR
        {
            $$ = PASS($1);
        }
    ;

CONSTANT_TUPLE
    : T_l_left_brackets COMMA_MAY_EMPTY T_l_right_brackets
        {
            $$ = REDUCE(list_of<ast::AstValueBase>($2));
        }
    | T_l_left_brackets EXPRESSION T_l_comma COMMA_EXPR T_l_right_brackets
        {
            $$ = REDUCE(prepended<ast::AstValueBase>($2, $4));
        }
    ;

CONSTANT_MAP
    : T_l_left_curly_braces CONSTANT_MAP_PAIRS T_l_right_curly_braces
        {
            $$ = REDUCE(ast::build_map_literal(items<ast::AstKeyValuePair>($2), false));
        }
    | T_l_left_curly_braces CONSTANT_MAP_PAIRS T_l_right_curly_braces T_l_mut
        {
            $$ = REDUCE(ast::build_map_literal(items<ast::AstKeyValuePair>($2), true));
        }
    ;

CONSTANT_MAP_PAIRS
    : CONSTANT_MAP_PAIR
        {
            $$ = REDUCE(list_of<ast::AstKeyValuePair>($1));
        }
    | CONSTANT_MAP_PAIRS T_l_comma CONSTANT_MAP_PAIR
        {
            $$ = REDUCE(appended<ast::AstKeyValuePair>($1, $3));
        }
    ;

CONSTANT_MAP_PAIR
    : /* empty */ %prec LOWER_THAN_RIGHT_CURLY
        {
            $$ = ABSENT;
        }
    | CONSTANT_ARRAY T_l_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_key_value(
                ctx->lex, $1.as<ast::AstValueArrayOrVec>(), $3.as<ast::AstValueBase>()));
        }
    ;

CALLABLE_LEFT
    : SCOPED_IDENTIFIER_FOR_VAL
        {
            $$ = REDUCE(ast::build_variable($1.as<ast::AstIdentifier>()));
        }
    ;

CALLABLE_RIGHT_WITH_BRACKET
    : T_l_left_brackets EXPRESSION T_l_right_brackets
        {
            $$ = PASS($2);
        }
    ;

SCOPED_IDENTIFIER_FOR_VAL
    : SCOPED_LIST_TYPEOF MAY_EMPTY_LEFT_TEMPLATE_ITEM
        {
            $$ = REDUCE(ast::build_type_scoped_identifier(
                ast::type_scoped_path_of($1),
                maybe_items<ast::AstTemplateArgument>($2)));
        }
    | SCOPED_LIST_NORMAL MAY_EMPTY_LEFT_TEMPLATE_ITEM
        {
            $$ = REDUCE(ast::build_scoped_identifier(
                ast::names($1), false, maybe_items<ast::AstTemplateArgument>($2)));
        }
    | SCOPED_LIST_GLOBAL MAY_EMPTY_LEFT_TEMPLATE_ITEM
        {
            $$ = REDUCE(ast::build_scoped_identifier(
                ast::names($1), true, maybe_items<ast::AstTemplateArgument>($2)));
        }
    ;

SCOPED_IDENTIFIER_FOR_TYPE
    : SCOPED_LIST_TYPEOF MAY_EMPTY_TEMPLATE_ITEM
        {
            $$ = REDUCE(ast::build_type_scoped_identifier(
                ast::type_scoped_path_of($1),
                maybe_items<ast::AstTemplateArgument>($2)));
        }
    | SCOPED_LIST_NORMAL MAY_EMPTY_TEMPLATE_ITEM
        {
            $$ = REDUCE(ast::build_scoped_identifier(
                ast::names($1), false, maybe_items<ast::AstTemplateArgument>($2)));
        }
    | SCOPED_LIST_GLOBAL MAY_EMPTY_TEMPLATE_ITEM
        {
            $$ = REDUCE(ast::build_scoped_identifier(
                ast::names($1), true, maybe_items<ast::AstTemplateArgument>($2)));
        }
    ;

SCOPED_LIST_TYPEOF
    : TYPEOF SCOPING_LIST
        {
            $$ = REDUCE(prepended<ast::AstBase>($1, $2));
        }
    ;

SCOPED_LIST_NORMAL
    : AST_TOKEN_IDENTIFER SCOPING_LIST
        {
            $$ = REDUCE(prepended<ast::AstToken>($1, $2));
        }
    | AST_TOKEN_IDENTIFER
        {
            $$ = REDUCE(list_of<ast::AstToken>($1));
        }
    ;

SCOPED_LIST_GLOBAL
    : SCOPING_LIST
        {
            $$ = PASS($1);
        }
    ;

SCOPING_LIST
    : T_l_scopeing AST_TOKEN_IDENTIFER
        {
            $$ = REDUCE(list_of<ast::AstToken>($2));
        }
    | T_l_scopeing AST_TOKEN_IDENTIFER SCOPING_LIST
        {
            $$ = REDUCE(prepended<ast::AstToken>($2, $3));
        }
    ;

LEFT
    : CALLABLE_LEFT
        {
            $$ = PASS($1);
        }
    | FACTOR_TYPE_CASTING T_l_index_begin EXPRESSION T_l_index_end
        {
            $$ = REDUCE(ast::build_index(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | FACTOR_TYPE_CASTING T_l_index_point INDEX_POINT_TARGET
        {
            $$ = REDUCE(ast::build_index(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

INDEX_POINT_TARGET
    : IDENTIFIER
        {
            $$ = REDUCE(ast::build_string_literal($1.text()));
        }
    | T_l_literal_integer
        {
            $$ = REDUCE(ast::build_integer_literal($1.text()));
        }
    ;

DIRECT_CALLABLE_TARGET
    : CALLABLE_LEFT
        {
            $$ = PASS($1);
        }
    | CALLABLE_RIGHT_WITH_BRACKET
        {
            $$ = PASS($1);
        }
    | FUNC_DEFINE
        {
            $$ = PASS($1);
        }
    ;

DIRECT_CALL_FIRST_ARG
    : FACTOR_TYPE_CASTING
        {
            $$ = PASS($1);
        }
    | ARGUMENT_EXPAND
        {
            $$ = PASS($1);
        }
    ;

ARGUMENT_LISTS
    : T_l_left_brackets COMMA_EXPR T_l_right_brackets
        {
            $$ = PASS($2);
        }
    ;

ARGUMENT_LISTS_MAY_EMPTY
    : ARGUMENT_LISTS
        {
            $$ = PASS($1);
        }
    | /* empty */ %prec LOWER_THAN_LEFT_BRACKETS
        {
            $$ = REDUCE(empty_list());
        }
    ;

FUNCTION_CALL
    : FACTOR ARGUMENT_LISTS
        {
            $$ = REDUCE(ast::build_function_call(
                $1.as<ast::AstValueBase>(), items<ast::AstValueBase>($2)));
        }
    | DIRECT_CALLABLE_VALUE ARGUMENT_LISTS_MAY_EMPTY
        {
            $$ = REDUCE(ast::append_call_arguments(
                $1.as<ast::AstValueFunctionCall>(), items<ast::AstValueBase>($2)));
        }
    ;

DIRECT_CALLABLE_VALUE
    : DIRECT_CALL_FIRST_ARG T_l_direct DIRECT_CALLABLE_TARGET
        {
            $$ = REDUCE(ast::build_direct_call(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

INV_DIRECT_CALL_FIRST_ARG
    : SINGLE_VALUE
        {
            $$ = PASS($1);
        }
    | ARGUMENT_EXPAND
        {
            $$ = PASS($1);
        }
    ;

INV_FUNCTION_CALL
    : FUNCTION_CALL T_l_inv_direct INV_DIRECT_CALL_FIRST_ARG
        {
            $$ = REDUCE(ast::build_inverse_call(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    | DIRECT_CALLABLE_TARGET T_l_inv_direct INV_DIRECT_CALL_FIRST_ARG
        {
            $$ = REDUCE(ast::build_inverse_call(
                $1.as<ast::AstValueBase>(), $3.as<ast::AstValueBase>()));
        }
    ;

COMMA_EXPR
    : COMMA_EXPR_ITEMS COMMA_MAY_EMPTY
        {
            $$ = PASS($1);
        }
    | COMMA_MAY_EMPTY
        {
            $$ = REDUCE(list_of<ast::AstValueBase>($1));
        }
    ;

COMMA_EXPR_ITEMS
    : EXPRESSION
        {
            $$ = REDUCE(list_of<ast::AstValueBase>($1));
        }
    | COMMA_EXPR_ITEMS T_l_comma EXPRESSION
        {
            $$ = REDUCE(appended<ast::AstValueBase>($1, $3));
        }
    ;

COMMA_MAY_EMPTY
    : T_l_comma
        {
            $$ = ABSENT;
        }
    | /* empty */
        {
            $$ = ABSENT;
        }
    ;

MAY_EMPTY_TEMPLATE_ITEM
    : TYPE_TEMPLATE_ITEM
        {
            $$ = PASS($1);
        }
    | /* empty */ %prec LOWER_THAN_LESS
        {
            $$ = ABSENT;
        }
    ;

MAY_EMPTY_LEFT_TEMPLATE_ITEM
    : /* empty */
        {
            $$ = ABSENT;
        }
    | LEFT_TEMPLATE_ITEM
        {
            $$ = PASS($1);
        }
    ;

LEFT_TEMPLATE_ITEM
    : T_l_template_using_begin TEMPLATE_ARGUMENT_LIST T_l_larg
        {
            $$ = KEEP($2);
        }
    ;

TYPE_TEMPLATE_ITEM
    : T_l_less TEMPLATE_ARGUMENT_LIST T_l_larg
        {
            $$ = KEEP($2);
        }
    | LEFT_TEMPLATE_ITEM
        {
            $$ = PASS($1);
        }
    ;

TEMPLATE_ARGUMENT_LIST
    : TEMPLATE_ARGUMENT_ITEM
        {
            $$ = REDUCE(list_of<ast::AstTemplateArgument>($1));
        }
    | TEMPLATE_ARGUMENT_LIST T_l_comma TEMPLATE_ARGUMENT_ITEM
        {
            $$ = REDUCE(appended<ast::AstTemplateArgument>($1, $3));
        }
    ;

TEMPLATE_ARGUMENT_ITEM
    : TYPE
        {
            $$ = REDUCE(ast::build_type_template_argument($1.as<ast::AstTypeHolder>()));
        }
    | T_l_left_curly_braces EXPRESSION T_l_right_curly_braces
        {
            $$ = REDUCE(ast::build_value_template_argument($2.as<ast::AstValueBase>()));
        }
    ;

DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY
    : /* empty */
        {
            $$ = ABSENT;
        }
    | DEFINE_TEMPLATE_PARAM_ITEM
        {
            $$ = PASS($1);
        }
    ;

DEFINE_TEMPLATE_PARAM_ITEM
    : T_l_less DEFINE_TEMPLATE_PARAM_LIST T_l_larg
        {
            $$ = KEEP($2);
        }
    ;

DEFINE_TEMPLATE_PARAM_LIST
    : DEFINE_TEMPLATE_PARAM
        {
            $$ = REDUCE(list_of<ast::AstTemplateParam>($1));
        }
    | DEFINE_TEMPLATE_PARAM_LIST T_l_comma DEFINE_TEMPLATE_PARAM
        {
            $$ = REDUCE(appended<ast::AstTemplateParam>($1, $3));
        }
    ;

DEFINE_TEMPLATE_PARAM
    : IDENTIFIER
        {
            $$ = REDUCE(ast::build_template_param($1.identifier(), std::nullopt));
        }
    | IDENTIFIER T_l_typemark TYPE
        {
            $$ = REDUCE(ast::build_template_param(
                $1.identifier(), $3.as<ast::AstTypeHolder>()));
        }
    ;

DECL_UNION
    : DECL_ATTRIBUTE T_l_union ACCESS_MODIFIER_MAY_EMPTY AST_TOKEN_IDENTIFER DEFINE_TEMPLATE_PARAM_ITEM_MAY_EMPTY T_l_left_curly_braces UNION_ITEMS T_l_right_curly_braces
        {
            $$ = REDUCE(ast::build_union_declare(
                $1.maybe<ast::AstDeclareAttribue>(), ast::access_modifier($3),
                $4.as<ast::AstToken>(), maybe_items<ast::AstTemplateParam>($5),
                items<ast::AstUnionItem>($7)));
        }
    ;

UNION_ITEMS
    : UNION_ITEM_LIST COMMA_MAY_EMPTY
        {
            $$ = PASS($1);
        }
    ;

UNION_ITEM_LIST
    : UNION_ITEM
        {
            $$ = REDUCE(list_of<ast::AstUnionItem>($1));
        }
    | UNION_ITEM_LIST T_l_comma UNION_ITEM
        {
            $$ = REDUCE(appended<ast::AstUnionItem>($1, $3));
        }
    ;

UNION_ITEM
    : ACCESS_MODIFIER_MAY_EMPTY IDENTIFIER
        {
            $$ = REDUCE(ast::build_union_item(
                ast::access_modifier($1), $2.identifier(), std::nullopt));
        }
    | ACCESS_MODIFIER_MAY_EMPTY IDENTIFIER T_l_left_brackets TYPE T_l_right_brackets
        {
            $$ = REDUCE(ast::build_union_item(
                ast::access_modifier($1), $2.identifier(), $4.as<ast::AstTypeHolder>()));
        }
    ;

MATCH_BLOCK
    : T_l_match T_l_left_brackets EXPRESSION T_l_right_brackets T_l_left_curly_braces MATCH_CASES T_l_right_curly_braces
        {
            $$ = REDUCE(ast::build_match(
                $3.as<ast::AstValueBase>(), items<ast::AstMatchCase>($6)));
        }
    ;

MATCH_CASES
    : MATCH_CASE
        {
            $$ = REDUCE(list_of<ast::AstMatchCase>($1));
        }
    | MATCH_CASES MATCH_CASE
        {
            $$ = REDUCE(appended<ast::AstMatchCase>($1, $2));
        }
    ;

MATCH_CASE
    : PATTERN_UNION_CASE T_l_question BLOCKED_SENTENCE
        {
            $$ = REDUCE(ast::build_match_case(
                $1.as<ast::AstPatternBase>(), $3.as<ast::AstScope>()));
        }
    ;

PATTERN_UNION_CASE
    : IDENTIFIER
        {
            $$ = REDUCE(ast::build_union_pattern($1.identifier(), std::nullopt));
        }
    | IDENTIFIER T_l_left_brackets DEFINE_PATTERN T_l_right_brackets
        {
            $$ = REDUCE(ast::build_union_pattern(
                $1.identifier(), $3.as<ast::AstPatternBase>()));
        }
    ;

STRUCT_INSTANCE_BEGIN
    : STRUCTABLE_TYPE_FOR_CONSTRUCT
        {
            $$ = PASS($1);
        }
    | T_l_struct
        {
            $$ = ABSENT;
        }
    ;

STRUCT_MEMBER_INITS
    : STRUCT_MEMBER_INITS_EMPTY
        {
            $$ = REDUCE(empty_list());
        }
    | STRUCT_MEMBERS_INIT_LIST COMMA_MAY_EMPTY
        {
            $$ = PASS($1);
        }
    ;

STRUCT_MEMBER_INITS_EMPTY
    : /* empty */
        {
            $$ = ABSENT;
        }
    | T_l_comma
        {
            $$ = ABSENT;
        }
    ;

STRUCT_MEMBERS_INIT_LIST
    : STRUCT_MEMBER_INIT_ITEM
        {
            $$ = REDUCE(list_of<ast::AstStructFieldValuePair>($1));
        }
    | STRUCT_MEMBERS_INIT_LIST T_l_comma STRUCT_MEMBER_INIT_ITEM
        {
            $$ = REDUCE(appended<ast::AstStructFieldValuePair>($1, $3));
        }
    ;

STRUCT_MEMBER_INIT_ITEM
    : IDENTIFIER T_l_assign EXPRESSION
        {
            $$ = REDUCE(ast::build_field_value($1.identifier(), $3.as<ast::AstValueBase>()));
        }
    ;

DEFINE_PATTERN
    : IDENTIFIER
        {
            $$ = REDUCE(ast::build_single_pattern(false, $1.identifier(), std::nullopt));
        }
    | T_l_mut IDENTIFIER
        {
            $$ = REDUCE(ast::build_single_pattern(true, $2.identifier(), std::nullopt));
        }
    | T_l_left_brackets DEFINE_PATTERN_LIST T_l_right_brackets
        {
            $$ = REDUCE(ast::build_tuple_pattern(items<ast::AstPatternBase>($2)));
        }
    | T_l_left_brackets COMMA_MAY_EMPTY T_l_right_brackets
        {
            $$ = REDUCE(ast::build_tuple_pattern({}));
        }
    | STRUCT_PATTERN
        {
            $$ = PASS($1);
        }
    ;

/* `Point{x, mut v = y, ...}` destructures a value of the named type,
   `struct{x, y}` one of an anonymous struct type. A member reads like a let,
   `pattern = member`; `x` is `x = x`. Without `...` every member has to be
   written. */
STRUCT_PATTERN
    : STRUCT_PATTERN_HEAD T_l_left_curly_braces STRUCT_PATTERN_FIELDS T_l_right_curly_braces
        {
            $$ = REDUCE(ast::build_struct_pattern(
                $1.maybe<ast::AstIdentifier>(),
                items<ast::AstStructPatternField>($3),
                false));
        }
    | STRUCT_PATTERN_HEAD T_l_left_curly_braces STRUCT_PATTERN_FIELD_LIST T_l_comma T_l_variadic_sign T_l_right_curly_braces
        {
            $$ = REDUCE(ast::build_struct_pattern(
                $1.maybe<ast::AstIdentifier>(),
                items<ast::AstStructPatternField>($3),
                true));
        }
    | STRUCT_PATTERN_HEAD T_l_left_curly_braces T_l_variadic_sign T_l_right_curly_braces
        {
            $$ = REDUCE(ast::build_struct_pattern(
                $1.maybe<ast::AstIdentifier>(), {}, true));
        }
    ;

STRUCT_PATTERN_HEAD
    : T_l_struct
        {
            $$ = ABSENT;
        }
    | STRUCT_PATTERN_NAME
        {
            $$ = PASS($1);
        }
    ;

STRUCT_PATTERN_NAME
    : SCOPED_LIST_NORMAL
        {
            $$ = REDUCE(ast::build_scoped_identifier(ast::names($1), false, std::nullopt));
        }
    | SCOPED_LIST_GLOBAL
        {
            $$ = REDUCE(ast::build_scoped_identifier(ast::names($1), true, std::nullopt));
        }
    ;

STRUCT_PATTERN_FIELDS
    : /* empty */
        {
            $$ = REDUCE(empty_list());
        }
    | STRUCT_PATTERN_FIELD_LIST COMMA_MAY_EMPTY
        {
            $$ = PASS($1);
        }
    ;

STRUCT_PATTERN_FIELD_LIST
    : STRUCT_PATTERN_FIELD
        {
            $$ = REDUCE(list_of<ast::AstStructPatternField>($1));
        }
    | STRUCT_PATTERN_FIELD_LIST T_l_comma STRUCT_PATTERN_FIELD
        {
            $$ = REDUCE(appended<ast::AstStructPatternField>($1, $3));
        }
    ;

/* `x`, which is `x = x`, or `pattern = member`. */
STRUCT_PATTERN_FIELD
    : STRUCT_PATTERN_SHORTHAND
        {
            $$ = REDUCE(ast::build_struct_pattern_shorthand_field(
                $1.as<ast::AstPatternBase>()));
        }
    | DEFINE_PATTERN T_l_assign IDENTIFIER
        {
            $$ = REDUCE(ast::build_struct_pattern_field(
                $1.as<ast::AstPatternBase>(), $3.identifier()));
        }
    ;

/* The pattern of the shorthand `x`: a binding named after the member. */
STRUCT_PATTERN_SHORTHAND
    : IDENTIFIER
        {
            $$ = REDUCE(ast::build_single_pattern(false, $1.identifier(), std::nullopt));
        }
    ;

DEFINE_PATTERN_WITH_TEMPLATE
    : IDENTIFIER DEFINE_TEMPLATE_PARAM_ITEM
        {
            $$ = REDUCE(ast::build_single_pattern(
                false, $1.identifier(), items<ast::AstTemplateParam>($2)));
        }
    | T_l_mut IDENTIFIER DEFINE_TEMPLATE_PARAM_ITEM
        {
            $$ = REDUCE(ast::build_single_pattern(
                true, $2.identifier(), items<ast::AstTemplateParam>($3)));
        }
    ;

DEFINE_PATTERN_LIST
    : DEFINE_PATTERN_ITEMS COMMA_MAY_EMPTY
        {
            $$ = PASS($1);
        }
    ;

DEFINE_PATTERN_ITEMS
    : DEFINE_PATTERN
        {
            $$ = REDUCE(list_of<ast::AstPatternBase>($1));
        }
    | DEFINE_PATTERN_ITEMS T_l_comma DEFINE_PATTERN
        {
            $$ = REDUCE(appended<ast::AstPatternBase>($1, $3));
        }
    ;

AST_TOKEN_IDENTIFER
    : IDENTIFIER
        {
            $$ = REDUCE(ast::written_name($1.identifier()));
        }
    ;

AST_TOKEN_NIL
    : T_l_nil
        {
            $$ = REDUCE(ast::build_nil_identifier());
        }
    ;

IDENTIFIER
    : T_l_identifier
        {
            $$ = PASS($1);
        }
    ;

USELESS_TOKEN
    : T_l_double_index_point
        {
            $$ = REDUCE(::wo::parser::reject_token(ctx->lex, $1.text()));
        }
    | T_l_unknown_token
        {
            $$ = REDUCE(::wo::parser::reject_token(ctx->lex, $1.text()));
        }
    | T_l_macro
        {
            $$ = ABSENT;

            ctx->lex.record_diagnose(
                ::wo::lexer::msglevel_t::error,
                $1.begin.row_no,
                $1.begin.col_no,
                $1.end.row_no,
                $1.end.col_no,
                ctx->lex.get_source_path(),
                ::wo::diagnose::parser::err_unknown_macro_named{
                    $1.tok_identifier->c_str() });
        }
    ;

%%
