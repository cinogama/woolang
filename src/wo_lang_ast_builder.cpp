#include "wo_afx.hpp"

#include "wo_lang_ast_builder.hpp"

namespace wo
{
    using namespace ast;
    using namespace std;
#ifndef WO_DISABLE_COMPILER
    namespace ast
    {
        namespace
        {
            /* The `...` that may close a list of parameters or of types. */
            bool is_variadic_marker(const AstBase* node)
            {
                return node->node_type == AstBase::AST_TOKEN;
            }

            /* An element of a list the grammar declares with more than one
             * element type, e.g. a parameter or the `...` that closes the
             * list. */
            template<typename T>
            T* is_a(AstBase* node)
            {
                return parser::detail::element<T>(node);
            }

            wo_pstring_t name_of(const AstToken* written)
            {
                return written->m_token.identifier;
            }

            /* The last name of a path is the one looked up, the others are
             * its scope. */
            wo_pstring_t split_path(vector<wo_pstring_t>& path)
            {
                wo_assert(!path.empty());

                auto* name = path.back();
                path.pop_back();
                return name;
            }

            /* `x =>> f` is `bind(x, f)`, `x ->> f` is `map(x, f)`. */
            AstValueFunctionCall* build_monad_call(
                wo_pstring_t monad, AstValueBase* value, AstValueBase* function)
            {
                auto* monad_identifier = new AstIdentifier(monad);
                auto* monad_variable = new AstValueVariable(monad_identifier);
                auto* monad_call = new AstValueFunctionCall(true, monad_variable, { value, function });

                // Update source location
                monad_identifier->source_location = value->source_location;
                monad_variable->source_location = value->source_location;

                return monad_call;
            }

            /* `expression as string`, whose type is located where `at` was. */
            AstValueTypeCast* cast_to_string(AstValueBase* value, const AstBase::source_location_t& at)
            {
                auto* string_identifier = new AstIdentifier(WO_PSTR(string), nullopt, {}, true);
                auto* string_type = new AstTypeHolder(string_identifier);
                auto* cast = new AstValueTypeCast(string_type, value, false);

                // Update source location
                string_identifier->source_location = at;
                string_type->source_location = at;

                return cast;
            }

        /* A named function is a `let` of one lambda: `func f(..) {}`
             * defines the variable `f`. */
            AstVariableDefines* define_function(
                const optional<AstDeclareAttribue*>& attribute,
                AstToken* name,
                const optional<template_params_t>& template_params,
                AstValueFunction* function)
            {
                auto* pattern = new AstPatternSingle(false, name_of(name), template_params);
                auto* definition = new AstVariableDefineItem(pattern, function);

                auto* defines = new AstVariableDefines(attribute);
                defines->m_definitions.push_back(definition);

                // Update source location
                function->source_location = name->source_location;
                pattern->source_location = name->source_location;
                definition->source_location = name->source_location;

                return defines;
            }
        }

        ///////////////////////////////////////////////////////////////////////
        // Views of the slots the generic ones in wo_lang_parser.hpp cannot name.

        optional<accessc_attrib> access_modifier(const parser::value& modifier)
        {
            if (modifier.is_absent())
                return nullopt;

            auto access = modifier.as<AstDeclareAttribue>()->m_access;
            wo_assert(access.has_value(), "An access modifier that carries none.");
            return access;
        }

        vector<wo_pstring_t> names(const parser::value& identifiers)
        {
            vector<wo_pstring_t> result;
            for (auto* written : parser::items<AstToken>(identifiers))
                result.push_back(name_of(written));
            return result;
        }

        AstBase* block_content(const parser::value& block)
        {
            AstBase* node = block.as();
            if (node->node_type == AstBase::AST_SCOPE)
                return static_cast<AstScope*>(node)->m_body;

            return node;
        }

        optional<AstScope*> type_block(const parser::value& block)
        {
            if (block.is_absent())
                return nullopt;

            // `{}` declares nothing, like `;`.
            AstBase* node = block.as();
            if (node->node_type == AstBase::AST_EMPTY)
                return nullopt;

            return is_a<AstScope>(node);
        }

        type_scoped_path type_scoped_path_of(const parser::value& path)
        {
            const auto& nodes = path.as<AstList>()->m_list;
            wo_assert(nodes.size() >= 2, "typeof(T)::name needs a name after the type.");

            type_scoped_path result{};
            result.from_type = is_a<AstTypeHolder>(nodes.front());
            for (size_t i = 1; i < nodes.size(); ++i)
                result.names.push_back(name_of(is_a<AstToken>(nodes[i])));
            return result;
        }

        function_parameters parameters(lexer& lex, const parser::value& list)
        {
            function_parameters result{};
            for (auto* node : list.as<AstList>()->m_list)
            {
                if (result.is_variadic)
                    (void)lex.record_lang_error(
                        lexer::msglevel_t::error, node,
                        diagnose::parser::err_arg_define_after_variadic{});

                if (is_variadic_marker(node))
                    result.is_variadic = true;
                else
                    result.items.push_back(is_a<AstFunctionParameterDeclare>(node));
            }
            return result;
        }

        ///////////////////////////////////////////////////////////////////////
        // Sentences

        AstEmpty* empty_statement()
        {
            return new AstEmpty();
        }

        AstScope* as_block(AstBase* sentence)
        {
            if (sentence->node_type == AstBase::AST_SCOPE)
                return static_cast<AstScope*>(sentence);

            return new AstScope(sentence);
        }

        AstEchoForREPL* build_echo_for_repl(AstValueBase* expression)
        {
            return new AstEchoForREPL(expression);
        }

        AstLabeled* build_labeled(wo_pstring_t label, AstBase* loop)
        {
            return new AstLabeled(label, loop);
        }

        AstBreak* build_break(optional<wo_pstring_t> label)
        {
            return new AstBreak(label);
        }

        AstContinue* build_continue(optional<wo_pstring_t> label)
        {
            return new AstContinue(label);
        }

        AstReturn* build_return(optional<AstValueBase*> value)
        {
            return new AstReturn(value);
        }

        AstDefer* build_defer(AstScope* body)
        {
            body->m_is_defer_scope = true;
            return new AstDefer(body);
        }

        AstIf* build_if(AstValueBase* condition, AstBase* body, optional<AstBase*> else_body)
        {
            return new AstIf(condition, body, else_body);
        }

        AstWhile* build_while(AstValueBase* condition, AstScope* body)
        {
            return new AstWhile(condition, body);
        }

        AstFor* build_for(
            optional<AstBase*> initial,
            optional<AstValueBase*> condition,
            optional<AstValueBase*> step,
            AstScope* body)
        {
            return new AstFor(initial, condition, step, body);
        }

        AstForeach* build_foreach(AstPatternBase* pattern, AstValueBase* container, AstScope* body)
        {
            return new AstForeach(pattern, container, body);
        }

        AstMatch* build_match(AstValueBase* value, vector<AstMatchCase*> cases)
        {
            return new AstMatch(value, cases);
        }

        AstMatchCase* build_match_case(AstPatternBase* pattern, AstScope* body)
        {
            return new AstMatchCase(pattern, body);
        }

        ///////////////////////////////////////////////////////////////////////
        // Declarations

        optional<AstBase*> build_import(parser::context& ctx, AstList* path, bool export_imports)
        {
            lexer& lex = ctx.lex;
            string joined_path;
            string filename;

            // Reserve some space to avoid repeated reallocations when concatenating path components.
            joined_path.reserve(path->m_list.size() * 8 + 16);

            bool first = true;
            for (auto* scope : path->m_list)
            {
                filename = *name_of(is_a<AstToken>(scope));

                if (first)
                    first = false;
                else
                    joined_path += "/";

                joined_path += filename;
            }

            // try canonical candidate paths without reconstructing strings multiple times
            const string candidate1 = joined_path + ".wo";
            string src_full_path;
            if (!check_virtual_file_path(candidate1, optional(&lex), &src_full_path))
            {
                const string candidate2 = joined_path + "/" + filename + ".wo";
                if (!check_virtual_file_path(candidate2, optional(&lex), &src_full_path))
                {
                    (void)lex.record_lang_error(
                        lexer::msglevel_t::error, path,
                        diagnose::parser::err_cannot_open_file{ joined_path.c_str() });
                    return nullopt;
                }
            }

            wo_pstring_t src_full_path_pstr = wstring_pool::get_pstr(src_full_path);
            if (!lex.check_source_path_has_been_linked_in(src_full_path_pstr))
            {
                auto srcfile_stream = open_virtual_file_stream(src_full_path);
                if (srcfile_stream)
                {
                    auto new_lex = make_unique<lexer>(
                        &lex,
                        src_full_path_pstr,
                        std::move(srcfile_stream.value()),
                        nullopt,
                        lex.get_debug_level());

                    wo_assert(!ctx.pending_import.has_value());
                    ctx.pending_import.emplace(parser::context::import_request_t{
                        std::move(new_lex),
                        src_full_path_pstr,
                        export_imports,
                    });

                    // The nested parse runs before the next parser step, and
                    // records the import relationship once it succeeds.
                    return new AstEmpty();
                }
                else
                {
                    (void)lex.record_lang_error(
                        lexer::msglevel_t::error, path,
                        diagnose::parser::err_cannot_open_file{ joined_path.c_str() });
                    return nullopt;
                }
            }

            // Record import relationship.
            lex.record_import_relationship(src_full_path_pstr, export_imports);

            return new AstEmpty();
        }

        AstUsingNamespace* build_using_namespace(lexer& lex, const vector<AstToken*>& namespaces)
        {
            vector<wo_pstring_t> used_namespaces;
            for (auto* namespace_token : namespaces)
            {
                auto* namespace_pstr = name_of(namespace_token);
                if (namespace_pstr == WO_PSTR(unsafe))
                    (void)lex.record_lang_error(
                        lexer::msglevel_t::error, namespace_token,
                        diagnose::parser::err_cannot_using_unsafe{});

                used_namespaces.push_back(namespace_pstr);
            }

            return new AstUsingNamespace(used_namespaces);
        }

        AstNamespace* build_namespace(vector<wo_pstring_t> nested_names, AstBase* content)
        {
            // `namespace a::b {}` nests: b is the inner one.
            AstBase* const body = content;
            for (auto name = nested_names.rbegin(); name != nested_names.rend(); ++name)
            {
                if (content != body)
                    content->source_location = body->source_location;

                content = new AstNamespace(*name, content);
            }

            wo_assert(!nested_names.empty());
            return static_cast<AstNamespace*>(content);
        }

        AstList* build_type_declaration(AstTypeDeclare* type, optional<AstScope*> block)
        {
            auto* result = new AstList();
            result->m_list.push_back(type);

            if (block)
            {
                AstBase* content = block.value()->m_body;
                auto* typed_namespace = new AstNamespace(type->m_typename, content);
                typed_namespace->source_location = content->source_location;

                result->m_list.push_back(typed_namespace);
            }

            return result;
        }

        AstTypeDeclare* build_type_declare(
            optional<AstDeclareAttribue*> attribute,
            wo_pstring_t name,
            optional<template_params_t> template_params,
            optional<accessc_attrib> construct_access,
            AstTypeHolder* base)
        {
            return new AstTypeDeclare(attribute, construct_access, name, template_params, base);
        }

        AstAliasTypeDeclare* build_alias_type(
            optional<AstDeclareAttribue*> attribute,
            wo_pstring_t name,
            optional<template_params_t> template_params,
            AstTypeHolder* target)
        {
            return new AstAliasTypeDeclare(attribute, name, template_params, target);
        }

        AstAliasValueDeclare* build_alias_value(
            optional<AstDeclareAttribue*> attribute,
            wo_pstring_t name,
            optional<template_params_t> template_params,
            AstIdentifier* target)
        {
            return new AstAliasValueDeclare(attribute, name, template_params, target);
        }

        AstEnumItem* build_enum_item(
            optional<accessc_attrib> access, wo_pstring_t name,
            optional<AstValueBase*> value)
        {
            return new AstEnumItem(access, name, value);
        }

        AstEnumDeclare* build_enum_declare(
            optional<AstDeclareAttribue*> attribute,
            optional<accessc_attrib> construct_access,
            AstToken* name,
            vector<AstEnumItem*> items)
        {
            return new AstEnumDeclare(attribute, construct_access, name, items);
        }

        AstUnionItem* build_union_item(
            optional<accessc_attrib> access, wo_pstring_t label,
            optional<AstTypeHolder*> type)
        {
            return new AstUnionItem(access, label, type);
        }

        AstUnionDeclare* build_union_declare(
            optional<AstDeclareAttribue*> attribute,
            optional<accessc_attrib> construct_access,
            AstToken* name,
            optional<template_params_t> template_params,
            vector<AstUnionItem*> items)
        {
            return new AstUnionDeclare(attribute, construct_access, name, template_params, items);
        }

        AstDeclareAttribue* build_declare_attribute(lifecycle_attrib lifecycle)
        {
            auto* attribute = new AstDeclareAttribue();
            attribute->m_lifecycle = lifecycle;
            return attribute;
        }

        AstDeclareAttribue* build_declare_attribute(external_attrib external)
        {
            auto* attribute = new AstDeclareAttribue();
            attribute->m_external = external;
            return attribute;
        }

        AstDeclareAttribue* build_declare_attribute(accessc_attrib access)
        {
            auto* attribute = new AstDeclareAttribue();
            attribute->m_access = access;
            return attribute;
        }

        optional<AstBase*> merge_declare_attributes(
            lexer& lex, AstDeclareAttribue* attribute, AstDeclareAttribue* modifier)
        {
            const auto is_repeated = [&lex, &modifier](bool already_declared) -> bool
                {
                    if (!already_declared)
                        return false;

                    (void)lex.record_lang_error(
                        lexer::msglevel_t::error, modifier,
                        diagnose::parser::err_repeat_attribute{});
                    return true;
                };

            if (modifier->m_lifecycle)
            {
                if (is_repeated(attribute->m_lifecycle.has_value()))
                    return nullopt;
                attribute->m_lifecycle = modifier->m_lifecycle;
            }

            if (modifier->m_external)
            {
                if (is_repeated(attribute->m_external.has_value()))
                    return nullopt;
                attribute->m_external = modifier->m_external;
            }

            if (modifier->m_access)
            {
                if (is_repeated(attribute->m_access.has_value()))
                    return nullopt;
                attribute->m_access = modifier->m_access;
            }

            // Update source location
            attribute->source_location.source_file = nullptr;
            return attribute;
        }

        ///////////////////////////////////////////////////////////////////////
        // Functions

        AstToken* written_name(wo_pstring_t name)
        {
            return new AstToken(token{ lex_type::l_identifier, name });
        }

        AstToken* variadic_marker()
        {
            return new AstToken(token{ lex_type::l_variadic_sign, nullptr });
        }

        AstFunctionParameterDeclare* build_parameter(
            AstPatternBase* pattern, optional<AstTypeHolder*> type)
        {
            return new AstFunctionParameterDeclare(pattern, type);
        }

        AstExternInformation* build_extern_information(
            AstValueBase* symbol, optional<AstValueBase*> library)
        {
            return new AstExternInformation(symbol, library);
        }

        AstVariableDefines* build_function_define(
            optional<AstDeclareAttribue*> attribute,
            AstToken* name,
            optional<template_params_t> template_params,
            function_parameters parameters,
            optional<AstTypeHolder*> return_type,
            optional<AstWhereConstraints*> where,
            AstBase* body)
        {
            return define_function(
                attribute, name, template_params,
                new AstValueFunction(
                    parameters.items, parameters.is_variadic,
                    nullopt, return_type, where, body));
        }

        AstVariableDefines* build_extern_function(
            AstExternInformation* extern_from,
            optional<AstDeclareAttribue*> attribute,
            AstToken* name,
            optional<template_params_t> template_params,
            function_parameters parameters,
            AstTypeHolder* return_type,
            optional<AstWhereConstraints*> where)
        {
            return define_function(
                attribute, name, template_params,
                new AstValueFunction(
                    parameters.items, parameters.is_variadic,
                    nullopt, return_type, where, extern_from));
        }

        AstValueFunction* build_lambda(
            optional<template_params_t> template_params,
            function_parameters parameters,
            optional<AstTypeHolder*> return_type,
            optional<AstWhereConstraints*> where,
            AstBase* body)
        {
            return new AstValueFunction(
                parameters.items, parameters.is_variadic,
                template_params, return_type, where, body);
        }

        AstValueFunction* build_expression_lambda(
            optional<template_params_t> template_params,
            function_parameters parameters,
            AstScope* expression,
            optional<AstVariableDefines*> where_definitions)
        {
            auto* body = new AstList();
            if (where_definitions)
                body->m_list.push_back(where_definitions.value());
            body->m_list.push_back(expression);

            auto* scope = new AstScope(body);

            // Update source location
            body->source_location = expression->source_location;
            scope->source_location = expression->source_location;

            return new AstValueFunction(
                parameters.items, parameters.is_variadic,
                template_params, nullopt, nullopt, scope);
        }

        AstVariableDefines* build_reversed_variable_defines(
            vector<AstVariableDefineItem*> definitions)
        {
            reverse(definitions.begin(), definitions.end());

            auto* defines = new AstVariableDefines(nullopt);
            defines->m_definitions = std::move(definitions);
            return defines;
        }

        AstWhereConstraints* build_where_constraints(vector<AstValueBase*> constraints)
        {
            return new AstWhereConstraints(constraints);
        }

        ///////////////////////////////////////////////////////////////////////
        // Variables

        AstVariableDefineItem* build_variable_define(AstPatternBase* pattern, AstValueBase* value)
        {
            return new AstVariableDefineItem(pattern, value);
        }

        AstVariableDefines* build_variable_defines(
            optional<AstDeclareAttribue*> attribute,
            vector<AstVariableDefineItem*> definitions)
        {
            auto* defines = new AstVariableDefines(attribute);
            defines->m_definitions = std::move(definitions);
            return defines;
        }

        ///////////////////////////////////////////////////////////////////////
        // Patterns

        AstPatternBase* build_single_pattern(
            bool is_mutable, wo_pstring_t name,
            optional<template_params_t> template_params)
        {
            if (name == WO_PSTR(_) && !template_params)
                return new AstPatternTakeplace();

            return new AstPatternSingle(is_mutable, name, template_params);
        }

        AstPatternTuple* build_tuple_pattern(vector<AstPatternBase*> fields)
        {
            return new AstPatternTuple(fields);
        }

        AstStructPatternField* build_struct_pattern_field(wo_pstring_t name, AstPatternBase* pattern)
        {
            return new AstStructPatternField(name, pattern);
        }

        AstStructPatternField* build_struct_pattern_shorthand_field(AstPatternBase* binding)
        {
            // `_` binds nothing, and names no member either.
            if (binding->node_type == AstBase::AST_PATTERN_TAKEPLACE)
                return new AstStructPatternField(WO_PSTR(_), binding);

            wo_assert(binding->node_type == AstBase::AST_PATTERN_SINGLE);
            return new AstStructPatternField(
                static_cast<AstPatternSingle*>(binding)->m_name, binding);
        }

        AstPatternStruct* build_struct_pattern(
            optional<AstIdentifier*> type_name,
            vector<AstStructPatternField*> fields, bool has_rest)
        {
            return new AstPatternStruct(type_name, has_rest, fields);
        }

        AstPatternBase* build_union_pattern(wo_pstring_t tag, optional<AstPatternBase*> field)
        {
            if (tag == WO_PSTR(_) && !field)
                return new AstPatternTakeplace();

            return new AstPatternUnion(tag, field);
        }

        AstPatternBase* build_assign_pattern(AstValueBase* lvalue)
        {
            switch (lvalue->node_type)
            {
            case AstBase::AST_VALUE_VARIABLE:
                return new AstPatternVariable(static_cast<AstValueVariable*>(lvalue));
            case AstBase::AST_VALUE_INDEX:
                return new AstPatternIndex(static_cast<AstValueIndex*>(lvalue));
            default:
                // LEFT is a variable or an index.
                wo_unreachable("Unknown pattern for assign.");
                return nullptr;
            }
        }

        ///////////////////////////////////////////////////////////////////////
        // Names and templates

        AstIdentifier* build_scoped_identifier(
            vector<wo_pstring_t> path, bool from_global,
            optional<template_arguments_t> template_arguments)
        {
            auto* name = split_path(path);
            return new AstIdentifier(name, template_arguments, path, from_global);
        }

        AstIdentifier* build_type_scoped_identifier(
            type_scoped_path path,
            optional<template_arguments_t> template_arguments)
        {
            auto* name = split_path(path.names);
            return new AstIdentifier(name, template_arguments, path.names, path.from_type);
        }

        AstIdentifier* build_nil_identifier()
        {
            return new AstIdentifier(WO_PSTR(nil), nullopt, {}, true);
        }

        AstTemplateArgument* build_type_template_argument(AstTypeHolder* type)
        {
            return new AstTemplateArgument(type);
        }

        AstTemplateArgument* build_value_template_argument(AstValueBase* value)
        {
            return new AstTemplateArgument(value);
        }

        AstTemplateParam* build_template_param(wo_pstring_t name, optional<AstTypeHolder*> marked_type)
        {
            return new AstTemplateParam(name, marked_type);
        }

        ///////////////////////////////////////////////////////////////////////
        // Types

        AstTypeHolder* build_type_from_name(AstIdentifier* name)
        {
            return new AstTypeHolder(name);
        }

        AstTypeHolder* build_typeof_type(AstValueBase* expression)
        {
            return new AstTypeHolder(expression);
        }

        AstTypeHolder* build_underlying_type(AstTypeHolder* type)
        {
            return new AstTypeHolder(type);
        }

        AstTypeHolder* mark_mutable_type(AstTypeHolder* type)
        {
            type->m_mutable_mark = AstTypeHolder::mutable_mark::MARK_AS_MUTABLE;

            // Update source location
            type->source_location.source_file = nullptr;
            return type;
        }

        AstTypeHolder* mark_immutable_type(AstTypeHolder* type)
        {
            type->m_mutable_mark = AstTypeHolder::mutable_mark::MARK_AS_IMMUTABLE;

            // Update source location
            type->source_location.source_file = nullptr;
            return type;
        }

        AstStructFieldDefine* build_struct_field(
            optional<accessc_attrib> access, wo_pstring_t name, AstTypeHolder* type)
        {
            return new AstStructFieldDefine(access, name, type);
        }

        optional<AstBase*> build_function_type(
            lexer& lex, AstList* parameter_types, AstTypeHolder* return_type)
        {
            AstTypeHolder::FunctionType type{};
            type.m_return_type = return_type;

            for (auto* node : parameter_types->m_list)
            {
                if (type.m_is_variadic)
                {
                    (void)lex.record_lang_error(
                        lexer::msglevel_t::error, node,
                        diagnose::parser::err_arg_define_after_variadic{});
                    return nullopt;
                }

                if (is_variadic_marker(node))
                    type.m_is_variadic = true;
                else
                    type.m_parameters.push_back(is_a<AstTypeHolder>(node));
            }

            return new AstTypeHolder(type);
        }

        optional<AstBase*> build_tuple_type(lexer& lex, AstList* fields)
        {
            vector<AstTypeHolder*> types;
            for (auto* field : fields->m_list)
            {
                if (field->node_type != AstBase::AST_TYPE_HOLDER)
                {
                    (void)lex.record_lang_error(
                        lexer::msglevel_t::error, field,
                        diagnose::parser::err_failed_to_create_tuple_with_vaarg{});
                    return nullopt;
                }

                types.push_back(static_cast<AstTypeHolder*>(field));
            }

            return new AstTypeHolder(AstTypeHolder::TupleType{ types });
        }

        optional<AstBase*> build_struct_type(lexer& lex, vector<AstStructFieldDefine*> fields)
        {
            unordered_set<wo_pstring_t> exist_field_name;
            for (auto* field : fields)
            {
                if (!exist_field_name.insert(field->m_name).second)
                {
                    (void)lex.record_lang_error(
                        lexer::msglevel_t::error, field,
                        diagnose::lang1::err_repeated_field_named{ field->m_name->c_str() });
                    return nullopt;
                }
            }

            return new AstTypeHolder(AstTypeHolder::StructureType{ fields });
        }

        ///////////////////////////////////////////////////////////////////////
        // Values

        AstValueLiteral* build_integer_literal(wo_pstring_t text)
        {
            auto* literal = new AstValueLiteral();
            literal->decide_final_constant_value(
                static_cast<woort_Int>(lexer::read_from_literal(text->c_str())));
            return literal;
        }

        AstValueLiteral* build_handle_literal(wo_pstring_t text)
        {
            auto* literal = new AstValueLiteral();
            literal->decide_final_constant_value(
                static_cast<woort_Handle>(lexer::read_from_unsigned_literal(text->c_str())));
            return literal;
        }

        AstValueLiteral* build_real_literal(wo_pstring_t text)
        {
            auto* literal = new AstValueLiteral();
            literal->decide_final_constant_value(static_cast<woort_Real>(stod(*text)));
            return literal;
        }

        AstValueLiteral* build_string_literal(wo_pstring_t text)
        {
            auto* literal = new AstValueLiteral();
            literal->decide_final_constant_value(text);
            return literal;
        }

        AstValueLiteral* build_nil_literal()
        {
            auto* literal = new AstValueLiteral();
            literal->decide_final_constant_value(ConstantValue());
            return literal;
        }

        AstValueLiteral* build_bool_literal(bool value)
        {
            auto* literal = new AstValueLiteral();
            literal->decide_final_constant_value(value);
            return literal;
        }

        AstValueTypeCast* build_char_literal(wo_pstring_t text)
        {
            char32_t char_literal;
            (void)woort_u8combineu32(text->data(), text->size(), &char_literal);

            auto* literal = new AstValueLiteral();
            literal->decide_final_constant_value(static_cast<int64_t>(char_literal));

            auto* char_type = new AstTypeHolder(
                new AstIdentifier(WO_PSTR(char), nullopt, {}, true));
            return new AstValueTypeCast(char_type, literal, false);
        }

        AstValueVariadicArgumentsPack* build_variadic_pack()
        {
            return new AstValueVariadicArgumentsPack();
        }

        AstValueVariable* build_variable(AstIdentifier* name)
        {
            return new AstValueVariable(name);
        }

        AstValueTypeid* build_typeid_type(AstTypeHolder* type)
        {
            return new AstValueTypeid(type);
        }

        AstValueTypeid* build_typeid_expression(AstValueBase* expression)
        {
            auto* type = new AstTypeHolder(expression);

            // Update source location
            type->source_location = expression->source_location;

            return new AstValueTypeid(type);
        }

        AstValueMarkAsMutable* build_mark_mutable(AstValueBase* value)
        {
            return new AstValueMarkAsMutable(value);
        }

        AstValueMarkAsImmutable* build_mark_immutable(AstValueBase* value)
        {
            return new AstValueMarkAsImmutable(value);
        }

        AstValueDoAsVoid* build_do_as_void(AstValueBase* value)
        {
            return new AstValueDoAsVoid(value);
        }

        AstValueTribleOperator* build_conditional(
            AstValueBase* condition, AstValueBase* true_value, AstValueBase* false_value)
        {
            return new AstValueTribleOperator(condition, true_value, false_value);
        }

        AstValueAssign* build_assign(
            AstValueAssign::assign_type type, bool valued,
            AstPatternBase* place, AstValueBase* right)
        {
            return new AstValueAssign(valued, type, place, right);
        }

        AstValueBinaryOperator* build_binary_operator(
            AstValueBinaryOperator::operator_type type, AstValueBase* left, AstValueBase* right)
        {
            return new AstValueBinaryOperator(type, left, right, true);
        }

        AstValueUnaryOperator* build_unary_operator(
            AstValueUnaryOperator::operator_type type, AstValueBase* operand)
        {
            return new AstValueUnaryOperator(type, operand);
        }

        AstValueTypeCast* build_type_cast(AstValueBase* value, AstTypeHolder* type)
        {
            return new AstValueTypeCast(type, value, true);
        }

        AstValueTypeCheckIs* build_type_check_is(AstValueBase* value, AstTypeHolder* type)
        {
            return new AstValueTypeCheckIs(type, value);
        }

        AstValueTypeCheckAssert* build_type_check_assert(AstValueBase* value, AstTypeHolder* type)
        {
            return new AstValueTypeCheckAssert(type, value);
        }

        AstFakeValueUnpack* build_unpack(AstValueBase* value)
        {
            return new AstFakeValueUnpack(value);
        }

        AstValueIndex* build_index(AstValueBase* container, AstValueBase* index)
        {
            return new AstValueIndex(container, index);
        }

        AstValueFunctionCall* build_function_call(
            AstValueBase* function, vector<AstValueBase*> arguments)
        {
            return new AstValueFunctionCall(false, function, arguments);
        }

        AstValueFunctionCall* build_direct_call(AstValueBase* first_argument, AstValueBase* function)
        {
            return new AstValueFunctionCall(true, function, { first_argument });
        }

        AstValueFunctionCall* append_call_arguments(
            AstValueFunctionCall* call, vector<AstValueBase*> arguments)
        {
            wo_assert(call->m_is_direct_call);

            for (auto* argument : arguments)
                call->m_arguments.push_back(argument);

            // Update source location
            call->source_location.source_file = nullptr;
            return call;
        }

        AstValueFunctionCall* build_inverse_call(AstValueBase* function, AstValueBase* argument)
        {
            AstValueFunctionCall* call;
            if (function->node_type == AstBase::AST_VALUE_FUNCTION_CALL)
            {
                call = static_cast<AstValueFunctionCall*>(function);

                // Update source location
                call->source_location.source_file = nullptr;
            }
            else
                call = new AstValueFunctionCall(false, function, {});

            if (call->m_is_direct_call)
            {
                // Behind the argument the call was made with.
                call->m_arguments.insert(call->m_arguments.cbegin() + 1, argument);
            }
            else
            {
                call->m_is_direct_call = true;
                call->m_arguments.insert(call->m_arguments.begin(), argument);
            }

            return call;
        }

        AstValueFunctionCall* build_bind_monad(AstValueBase* value, AstValueBase* function)
        {
            return build_monad_call(WO_PSTR(bind), value, function);
        }

        AstValueFunctionCall* build_map_monad(AstValueBase* value, AstValueBase* function)
        {
            return build_monad_call(WO_PSTR(map), value, function);
        }

        AstValueArrayOrVec* build_array_literal(vector<AstValueBase*> elements, bool is_vec)
        {
            return new AstValueArrayOrVec(elements, is_vec);
        }

        AstValueTuple* build_tuple_literal(vector<AstValueBase*> elements)
        {
            return new AstValueTuple(elements);
        }

        AstValueDictOrMap* build_map_literal(vector<AstKeyValuePair*> pairs, bool is_map)
        {
            return new AstValueDictOrMap(pairs, is_map);
        }

        optional<AstBase*> build_key_value(lexer& lex, AstValueArrayOrVec* key, AstValueBase* value)
        {
            if (key->m_making_vec || key->m_elements.size() != 1)
            {
                (void)lex.record_lang_error(
                    lexer::msglevel_t::error, key,
                    diagnose::parser::err_invalid_key_expr{});
                return nullopt;
            }

            // NOTE: Abandon the key node.

            return new AstKeyValuePair(key->m_elements.front(), value);
        }

        AstStructFieldValuePair* build_field_value(wo_pstring_t member, AstValueBase* value)
        {
            return new AstStructFieldValuePair(member, value);
        }

        optional<AstBase*> build_struct_literal(
            lexer& lex, optional<AstTypeHolder*> type,
            vector<AstStructFieldValuePair*> fields)
        {
            unordered_set<wo_pstring_t> exist_field_name;
            for (auto* field : fields)
            {
                if (!exist_field_name.insert(field->m_name).second)
                {
                    (void)lex.record_lang_error(
                        lexer::msglevel_t::error, field,
                        diagnose::lang1::err_repeated_field_named{ field->m_name->c_str() });
                    return nullopt;
                }
            }

            return new AstValueStruct(type, fields);
        }

        AstValueBase* build_format_string(
            AstValueLiteral* begin, AstValueBase* expression, AstValueLiteral* end)
        {
            // The inner addition lies where the format string begins; the
            // outer one is located by the rule, i.e. at the whole string.
            auto* head = new AstValueBinaryOperator(
                AstValueBinaryOperator::ADD, begin, expression, false);
            head->source_location = begin->source_location;

            return new AstValueBinaryOperator(
                AstValueBinaryOperator::ADD, head, end, false);
        }

        AstValueBase* build_format_cast(AstValueBase* expression)
        {
            return cast_to_string(expression, expression->source_location);
        }

        AstValueBase* build_format_concat(
            AstValueBase* ahead, AstValueLiteral* piece, AstValueBase* expression)
        {
            auto* cast = cast_to_string(expression, ahead->source_location);
            cast->source_location = ahead->source_location;

            // The inner addition lies where the format string begins; the
            // outer one is located by the rule.
            auto* head = new AstValueBinaryOperator(
                AstValueBinaryOperator::ADD, ahead, piece, false);
            head->source_location = ahead->source_location;

            return new AstValueBinaryOperator(
                AstValueBinaryOperator::ADD, head, cast, false);
        }
    }
#endif
}
