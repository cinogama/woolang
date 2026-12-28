#pragma once

#include "wo_lang_parser.hpp"
#include "wo_lang_ast.hpp"

namespace wo
{
#ifndef WO_DISABLE_COMPILER
    /* The build functions called from the actions in woolang.y, one per kind
     * of rule. Their parameters are the typed views of the right-hand side
     * (`as<T>()`, `maybe<T>()`, `items<T>()`, ...), so nothing in here checks
     * what the grammar already knows. A construct that need not be written is
     * a `std::optional`; a build that can fail returns one, after recording
     * its diagnostic. */
    namespace ast
    {
        using accessc_attrib = AstDeclareAttribue::accessc_attrib;
        using lifecycle_attrib = AstDeclareAttribue::lifecycle_attrib;
        using external_attrib = AstDeclareAttribue::external_attrib;
        using template_params_t = std::vector<AstTemplateParam*>;
        using template_arguments_t = std::vector<AstTemplateArgument*>;

        ///////////////////////////////////////////////////////////////////////
        // Views of the slots the generic ones in wo_lang_parser.hpp cannot name.

        /* The access modifier an ACCESS_MODIFIER_MAY_EMPTY carries. */
        std::optional<accessc_attrib> access_modifier(const parser::value& modifier);

        /* The names a list of identifiers carries. */
        std::vector<wo_pstring_t> names(const parser::value& identifiers);

        /* A written block is `{ ... }`, a scope, or `{}`, an empty statement. */
        AstBase* block_content(const parser::value& block);

        /* The namespace a `type ... { ... }` declares its members in; `;` and
         * `{}` declare none. */
        std::optional<AstScope*> type_block(const parser::value& block);

        /* `typeof(T)::a::b`: the type to look in, and the names after it. */
        struct type_scoped_path
        {
            AstTypeHolder* from_type;
            std::vector<wo_pstring_t> names;
        };

        type_scoped_path type_scoped_path_of(const parser::value& path);

        /* A parameter list: its parameters, and whether `...` closed it. */
        struct function_parameters
        {
            std::vector<AstFunctionParameterDeclare*> items;
            bool is_variadic;
        };

        /* A parameter that follows `...` is reported and kept. */
        function_parameters parameters(lexer& lex, const parser::value& list);

        ///////////////////////////////////////////////////////////////////////
        // Sentences

        /* `;`, `{}`: kept where it is a body on its own, dropped from lists. */
        AstEmpty* empty_statement();

        /* The body of a sentence that takes one: a block as written, or the
         * single sentence wrapped in one. */
        AstScope* as_block(AstBase* sentence);

        AstEchoForREPL* build_echo_for_repl(AstValueBase* expression);
        AstLabeled* build_labeled(wo_pstring_t label, AstBase* loop);
        AstBreak* build_break(std::optional<wo_pstring_t> label);
        AstContinue* build_continue(std::optional<wo_pstring_t> label);
        AstReturn* build_return(std::optional<AstValueBase*> value);
        AstDefer* build_defer(AstScope* body);
        AstIf* build_if(
            AstValueBase* condition, AstBase* body, std::optional<AstBase*> else_body);
        AstWhile* build_while(AstValueBase* condition, AstScope* body);
        AstFor* build_for(
            std::optional<AstBase*> initial,
            std::optional<AstValueBase*> condition,
            std::optional<AstValueBase*> step,
            AstScope* body);
        AstForeach* build_foreach(AstPatternBase* pattern, AstValueBase* container, AstScope* body);
        AstMatch* build_match(AstValueBase* value, std::vector<AstMatchCase*> cases);
        AstMatchCase* build_match_case(AstPatternBase* pattern, AstScope* body);

        ///////////////////////////////////////////////////////////////////////
        // Declarations

        /* `import a::b;` resolves the file and, unless this compilation has
         * already linked it in, stages a nested parse on `ctx.pending_import`
         * so yyparse switches to it before the next parser step. It leaves an
         * empty statement, which the lists drop. */
        std::optional<AstBase*> build_import(parser::context& ctx, AstList* path, bool export_imports);
        AstUsingNamespace* build_using_namespace(
            lexer& lex, const std::vector<AstToken*>& namespaces);
        AstNamespace* build_namespace(std::vector<wo_pstring_t> names, AstBase* content);

        /* `type Name: Base { ... }` is the type followed by a namespace of the
         * same name, which is left out when no block is written. */
        AstList* build_type_declaration(AstTypeDeclare* type, std::optional<AstScope*> block);
        AstTypeDeclare* build_type_declare(
            std::optional<AstDeclareAttribue*> attribute,
            wo_pstring_t name,
            std::optional<template_params_t> template_params,
            std::optional<accessc_attrib> construct_access,
            AstTypeHolder* base);
        AstAliasTypeDeclare* build_alias_type(
            std::optional<AstDeclareAttribue*> attribute,
            wo_pstring_t name,
            std::optional<template_params_t> template_params,
            AstTypeHolder* target);
        AstAliasValueDeclare* build_alias_value(
            std::optional<AstDeclareAttribue*> attribute,
            wo_pstring_t name,
            std::optional<template_params_t> template_params,
            AstIdentifier* target);

        AstEnumItem* build_enum_item(
            std::optional<accessc_attrib> access, wo_pstring_t name,
            std::optional<AstValueBase*> value);
        AstEnumDeclare* build_enum_declare(
            std::optional<AstDeclareAttribue*> attribute,
            std::optional<accessc_attrib> construct_access,
            AstToken* name,
            std::vector<AstEnumItem*> items);
        AstUnionItem* build_union_item(
            std::optional<accessc_attrib> access, wo_pstring_t label,
            std::optional<AstTypeHolder*> type);
        AstUnionDeclare* build_union_declare(
            std::optional<AstDeclareAttribue*> attribute,
            std::optional<accessc_attrib> construct_access,
            AstToken* name,
            std::optional<template_params_t> template_params,
            std::vector<AstUnionItem*> items);

        /* One modifier as written; DECL_ATTRIBUTE merges them into one. */
        AstDeclareAttribue* build_declare_attribute(lifecycle_attrib lifecycle);
        AstDeclareAttribue* build_declare_attribute(external_attrib external);
        AstDeclareAttribue* build_declare_attribute(accessc_attrib access);
        std::optional<AstBase*> merge_declare_attributes(
            lexer& lex, AstDeclareAttribue* attribute, AstDeclareAttribue* modifier);

        ///////////////////////////////////////////////////////////////////////
        // Functions

        AstToken* written_name(wo_pstring_t name);
        AstToken* variadic_marker();
        AstFunctionParameterDeclare* build_parameter(
            AstPatternBase* pattern, std::optional<AstTypeHolder*> type);
        AstExternInformation* build_extern_information(
            AstValueBase* symbol, std::optional<AstValueBase*> library);

        /* `func f(...) {}` defines the variable `f`; an overload defines the
         * variable its operator is named after. */
        AstVariableDefines* build_function_define(
            std::optional<AstDeclareAttribue*> attribute,
            AstToken* name,
            std::optional<template_params_t> template_params,
            function_parameters parameters,
            std::optional<AstTypeHolder*> return_type,
            std::optional<AstWhereConstraints*> where,
            AstBase* body);
        AstVariableDefines* build_extern_function(
            AstExternInformation* extern_from,
            std::optional<AstDeclareAttribue*> attribute,
            AstToken* name,
            std::optional<template_params_t> template_params,
            function_parameters parameters,
            AstTypeHolder* return_type,
            std::optional<AstWhereConstraints*> where);
        AstValueFunction* build_lambda(
            std::optional<template_params_t> template_params,
            function_parameters parameters,
            std::optional<AstTypeHolder*> return_type,
            std::optional<AstWhereConstraints*> where,
            AstBase* body);
        /* `\params = expression where ...;`: the definitions are evaluated
         * before the expression, in the order they are written. */
        AstValueFunction* build_expression_lambda(
            std::optional<template_params_t> template_params,
            function_parameters parameters,
            AstScope* expression,
            std::optional<AstVariableDefines*> where_definitions);
        AstVariableDefines* build_reversed_variable_defines(
            std::vector<AstVariableDefineItem*> definitions);
        AstWhereConstraints* build_where_constraints(std::vector<AstValueBase*> constraints);

        ///////////////////////////////////////////////////////////////////////
        // Variables

        AstVariableDefineItem* build_variable_define(AstPatternBase* pattern, AstValueBase* value);
        AstVariableDefines* build_variable_defines(
            std::optional<AstDeclareAttribue*> attribute,
            std::vector<AstVariableDefineItem*> definitions);

        ///////////////////////////////////////////////////////////////////////
        // Patterns

        /* `_` without template parameters is the placeholder. */
        AstPatternBase* build_single_pattern(
            bool is_mutable, wo_pstring_t name,
            std::optional<template_params_t> template_params);
        AstPatternTuple* build_tuple_pattern(std::vector<AstPatternBase*> fields);
        /* `pattern = member`: what the member is bound to, and the member. */
        AstStructPatternField* build_struct_pattern_field(AstPatternBase* pattern, wo_pstring_t name);
        /* The field of the shorthand `x`: the member the binding is named after. */
        AstStructPatternField* build_struct_pattern_shorthand_field(AstPatternBase* binding);
        /* `Point{...}` names the type it destructures; `struct{...}` passes
           nullopt. With has_rest the members that are not listed are ignored. */
        AstPatternStruct* build_struct_pattern(
            std::optional<AstIdentifier*> type_name,
            std::vector<AstStructPatternField*> fields, bool has_rest);
        AstPatternBase* build_union_pattern(wo_pstring_t tag, std::optional<AstPatternBase*> field);

        /* The left side of an assignment: a variable or an index. */
        AstPatternBase* build_assign_pattern(AstValueBase* lvalue);

        ///////////////////////////////////////////////////////////////////////
        // Names and templates

        /* `a::b::c`, `::a::b::c` or `typeof(T)::a::b::c`: the last name is the
         * one looked up, the others its scope. */
        AstIdentifier* build_scoped_identifier(
            std::vector<wo_pstring_t> path, bool from_global,
            std::optional<template_arguments_t> template_arguments);
        AstIdentifier* build_type_scoped_identifier(
            type_scoped_path path,
            std::optional<template_arguments_t> template_arguments);
        AstIdentifier* build_nil_identifier();
        AstTemplateArgument* build_type_template_argument(AstTypeHolder* type);
        AstTemplateArgument* build_value_template_argument(AstValueBase* value);
        AstTemplateParam* build_template_param(wo_pstring_t name, std::optional<AstTypeHolder*> marked_type);

        ///////////////////////////////////////////////////////////////////////
        // Types

        AstTypeHolder* build_type_from_name(AstIdentifier* name);
        AstTypeHolder* build_typeof_type(AstValueBase* expression);
        AstTypeHolder* build_underlying_type(AstTypeHolder* type);
        AstTypeHolder* mark_mutable_type(AstTypeHolder* type);
        AstTypeHolder* mark_immutable_type(AstTypeHolder* type);
        AstStructFieldDefine* build_struct_field(
            std::optional<accessc_attrib> access, wo_pstring_t name, AstTypeHolder* type);

        /* Both fail on a type that follows `...`. */
        std::optional<AstBase*> build_function_type(
            lexer& lex, AstList* parameter_types, AstTypeHolder* return_type);
        std::optional<AstBase*> build_tuple_type(lexer& lex, AstList* fields);

        /* Fails on a repeated field name. */
        std::optional<AstBase*> build_struct_type(lexer& lex, std::vector<AstStructFieldDefine*> fields);

        ///////////////////////////////////////////////////////////////////////
        // Values

        AstValueLiteral* build_integer_literal(wo_pstring_t text);
        AstValueLiteral* build_handle_literal(wo_pstring_t text);
        AstValueLiteral* build_real_literal(wo_pstring_t text);
        AstValueLiteral* build_string_literal(wo_pstring_t text);
        AstValueLiteral* build_nil_literal();
        AstValueLiteral* build_bool_literal(bool value);
        AstValueTypeCast* build_char_literal(wo_pstring_t text);
        AstValueVariadicArgumentsPack* build_variadic_pack();
        AstValueVariable* build_variable(AstIdentifier* name);
        AstValueTypeid* build_typeid_type(AstTypeHolder* type);
        AstValueTypeid* build_typeid_expression(AstValueBase* expression);

        AstValueMarkAsMutable* build_mark_mutable(AstValueBase* value);
        AstValueMarkAsImmutable* build_mark_immutable(AstValueBase* value);
        AstValueDoAsVoid* build_do_as_void(AstValueBase* value);
        AstValueTribleOperator* build_conditional(
            AstValueBase* condition, AstValueBase* true_value, AstValueBase* false_value);
        AstValueAssign* build_assign(
            AstValueAssign::assign_type type, bool valued,
            AstPatternBase* place, AstValueBase* right);
        AstValueBinaryOperator* build_binary_operator(
            AstValueBinaryOperator::operator_type type,
            AstValueBase* left, AstValueBase* right);
        AstValueUnaryOperator* build_unary_operator(
            AstValueUnaryOperator::operator_type type, AstValueBase* operand);
        AstValueTypeCast* build_type_cast(AstValueBase* value, AstTypeHolder* type);
        AstValueTypeCheckIs* build_type_check_is(AstValueBase* value, AstTypeHolder* type);
        AstValueTypeCheckAssert* build_type_check_assert(AstValueBase* value, AstTypeHolder* type);
        AstFakeValueUnpack* build_unpack(AstValueBase* value);
        AstValueIndex* build_index(AstValueBase* container, AstValueBase* index);

        AstValueFunctionCall* build_function_call(
            AstValueBase* function, std::vector<AstValueBase*> arguments);
        /* `a -> f` and `a |> f` call `f(a, ...)`; the arguments of a call
         * that follows are appended. */
        AstValueFunctionCall* build_direct_call(AstValueBase* first_argument, AstValueBase* function);
        AstValueFunctionCall* append_call_arguments(
            AstValueFunctionCall* call, std::vector<AstValueBase*> arguments);
        /* `f(a) <| b` makes `b` the first argument. */
        AstValueFunctionCall* build_inverse_call(AstValueBase* function, AstValueBase* argument);
        /* `x =>> f` is `bind(x, f)`, `x ->> f` is `map(x, f)`. */
        AstValueFunctionCall* build_bind_monad(AstValueBase* value, AstValueBase* function);
        AstValueFunctionCall* build_map_monad(AstValueBase* value, AstValueBase* function);

        AstValueArrayOrVec* build_array_literal(std::vector<AstValueBase*> elements, bool is_vec);
        AstValueTuple* build_tuple_literal(std::vector<AstValueBase*> elements);
        AstValueDictOrMap* build_map_literal(std::vector<AstKeyValuePair*> pairs, bool is_map);
        /* A key is a one-element array: `[k] = v`. */
        std::optional<AstBase*> build_key_value(lexer& lex, AstValueArrayOrVec* key, AstValueBase* value);
        AstStructFieldValuePair* build_field_value(wo_pstring_t member, AstValueBase* value);
        /* Fails on a repeated member. */
        std::optional<AstBase*> build_struct_literal(
            lexer& lex, std::optional<AstTypeHolder*> type,
            std::vector<AstStructFieldValuePair*> fields);

        /* `F"..{a}..{b}.."`: every expression is cast to string and the
         * pieces are added up left to right. */
        AstValueBase* build_format_string(
            AstValueLiteral* begin, AstValueBase* expression, AstValueLiteral* end);
        AstValueBase* build_format_cast(AstValueBase* expression);
        AstValueBase* build_format_concat(
            AstValueBase* ahead, AstValueLiteral* piece, AstValueBase* expression);
    }
#endif
}
