#include "wo_afx.hpp"

#include <set>
using namespace std;
using namespace wo;
using namespace ast;

namespace wo
{
namespace
{
const char* duplicate_c_string_n(const char* str, size_t len)
{
    char* new_str = (char*)malloc(len + 1);
    wo_assert(new_str != nullptr);

    memcpy(new_str, str, len);
    new_str[len] = '\0';
    return new_str;
}
const char* duplicate_c_string(const char* str)
{
    return duplicate_c_string_n(str, strlen(str));
}
}
}

#ifndef WO_DISABLE_COMPILER

static_assert(WO_NEED_LSP_API);

namespace wo
{
namespace
{
constexpr size_t LSPV2_SUB_VERSION = 5;
}
}

size_t wo_lspv2_sub_version(void)
{
    return LSPV2_SUB_VERSION;
}

namespace wo
{
    compile_result compile_impl(
        const char* virtual_src_path,
        const optional<const void*>& src_may_null,
        size_t src_len,
        const optional<lexer*>& append_macro_define_to_this_lexer,
        woort_IRv2DebugLevel debug_level,
        optional<woort_CodeEnv*>* out_env_if_success,
        optional<unique_ptr<lexer>>* out_lexer_if_failed,
        optional<unique_ptr<LangContext>>* out_langcontext_if_pass_grammar);
}

struct _wo_lspv2_source_meta
{
    compile_result m_step;

    AstAllocator m_origin_astbase_list;

    optional<woort_CodeEnv*> m_env_if_success;
    optional<unique_ptr<LangContext>> m_langcontext_if_passed_grammar;
    optional<unique_ptr<lexer>> m_lexer_if_failed;

    using value_or_type_expr_t = AstBase*;
    using expr_map_t = multimap<
        AstBase::location_t /* end place */, value_or_type_expr_t>;
    using expr_location_map_t = map<AstBase::location_t /* begin place */, expr_map_t>;
    using source_expr_collection_t = unordered_map<wo_pstring_t, expr_location_map_t>;
    source_expr_collection_t m_source_expr_collection;
};

wo_lspv2_source_meta* wo_lspv2_compile_to_meta(
    const char* virtual_src_path,
    const char* src)
{
    wstring_pool::begin_new_pool();

    wo_lspv2_source_meta* meta = new wo_lspv2_source_meta();

    AstAllocator old_ast_list;
    bool need_exchange_back =
        AstBase::exchange_this_thread_ast(
            old_ast_list);

    meta->m_step = compile_impl(
        virtual_src_path,
        src,
        src == nullptr ? 0 : strlen(src),
        nullopt,
        WOORT_IRv2_DEBUG_NONE,
        &meta->m_env_if_success,
        &meta->m_lexer_if_failed,
        &meta->m_langcontext_if_passed_grammar);

    AstBase::exchange_this_thread_ast(meta->m_origin_astbase_list);

    if (need_exchange_back)
        AstBase::exchange_this_thread_ast(old_ast_list);

    // Grammar passed, get more type information as possiable.
    if (meta->m_langcontext_if_passed_grammar.has_value())
    {
        for (auto* ast_base_instance : meta->m_origin_astbase_list.get_allocated_nodes_for_lspv2())
        {
            if (((ast_base_instance->node_type < AstBase::node_type_t::AST_VALUE_begin
                || ast_base_instance->node_type >= AstBase::node_type_t::AST_VALUE_end)
                && ast_base_instance->node_type != AstBase::node_type_t::AST_TYPE_HOLDER)
                || ast_base_instance->source_location.source_file == nullptr)
                continue;

            auto& record =
                meta->m_source_expr_collection[
                    ast_base_instance->source_location.source_file];

            if (ast_base_instance->node_type == AstBase::node_type_t::AST_TYPE_HOLDER)
            {
                AstTypeHolder* ast_type_holder =
                    static_cast<AstTypeHolder*>(ast_base_instance);

                if (ast_type_holder->m_LANG_determined_type.has_value())
                {
                    record[ast_base_instance->source_location.begin_at].insert(
                        make_pair(ast_base_instance->source_location.end_at, ast_type_holder));
                }
            }
            else
            {
                AstValueBase* ast_value =
                    static_cast<AstValueBase*>(ast_base_instance);

                if (ast_value->m_LANG_determined_type.has_value())
                {
                    record[ast_base_instance->source_location.begin_at].insert(
                        make_pair(ast_base_instance->source_location.end_at, ast_value));
                }
            }
        }
    }

    if (meta->m_lexer_if_failed.has_value())
        meta->m_lexer_if_failed.value()->drop_source_stream_for_lspv2();

    return meta;
}
void wo_lspv2_meta_free(wo_lspv2_source_meta* meta)
{
    if (!meta->m_origin_astbase_list.empty())
    {
        // free ast
        AstAllocator old_ast_list;
        bool need_exchange_back =
            AstBase::exchange_this_thread_ast(
                old_ast_list);

        (void)AstBase::exchange_this_thread_ast(
            meta->m_origin_astbase_list);

        AstBase::clean_this_thread_ast();

        if (need_exchange_back)
            AstBase::exchange_this_thread_ast(old_ast_list);
    }

    if (meta->m_env_if_success.has_value())
    {
        // Drop to let env free by GC.
        woort_CodeEnv_drop(meta->m_env_if_success.value());
    }

    delete meta;
    wstring_pool::end_pool();
}

struct _wo_lspv2_error_iter
{
    using error_iter_t = lexer::compiler_message_list_t::const_iterator;
    error_iter_t m_current;
    error_iter_t m_end;
};

wo_lspv2_error_iter* wo_lspv2_compile_err_iter(wo_lspv2_source_meta* meta)
{
    if (meta->m_lexer_if_failed.has_value())
    {
        auto& error_list = meta->m_lexer_if_failed->get()->get_current_error_frame();
        return new wo_lspv2_error_iter{
            error_list.cbegin(),
            error_list.cend() };
    }
    return nullptr;
}

wo_lspv2_error_info* wo_lspv2_compile_err_next(wo_lspv2_error_iter* iter)
{
    if (iter->m_current == iter->m_end)
    {
        delete iter;
        return nullptr;
    }
    else
    {
        auto& error = *(iter->m_current++);
        return new wo_lspv2_error_info{
            error.m_level == lexer::msglevel_t::error ? (
                WO_LSP_ERROR) : WO_LSP_INFORMATION,
            error.m_layer,
            duplicate_c_string(error.unwrap_describe().c_str()),
            wo_lspv2_location{
                duplicate_c_string(error.filename().c_str()),
                { error.m_range_begin[0], error.m_range_begin[1] },
                { error.m_range_end[0], error.m_range_end[1] },
            },
        };
    }
}

void wo_lspv2_err_info_free(wo_lspv2_error_info* info)
{
    free((void*)info->m_describe);
    free((void*)info->m_location.m_file_name);
    delete info;
}

struct _wo_lspv2_scope_iter
{
    using namespace_iter_t = decltype(lang_Namespace::m_sub_namespaces)::const_iterator;
    using scope_iter_t = decltype(lang_Scope::m_sub_scopes)::const_iterator;

    optional<namespace_iter_t> m_current_ns;
    optional<namespace_iter_t> m_end_ns;

    scope_iter_t m_current;
    scope_iter_t m_end;
};

wo_lspv2_scope* wo_lspv2_meta_get_global_scope(wo_lspv2_source_meta* meta)
{
    if (!meta->m_langcontext_if_passed_grammar.has_value())
        return nullptr;

    return reinterpret_cast<wo_lspv2_scope*>(
        meta->m_langcontext_if_passed_grammar.value()->m_root_namespace->m_this_scope.get());
}
wo_lspv2_scope_iter* wo_lspv2_scope_sub_scope_iter(wo_lspv2_scope* scope)
{
    lang_Scope* lang_scope = launder(reinterpret_cast<lang_Scope*>(scope));

    return new wo_lspv2_scope_iter{
        lang_scope->is_namespace_scope() ?
            optional(lang_scope->m_belongs_to_namespace->m_sub_namespaces.cbegin())
            : nullopt,
        lang_scope->is_namespace_scope() ?
            optional(lang_scope->m_belongs_to_namespace->m_sub_namespaces.cend())
            : nullopt,
        lang_scope->m_sub_scopes.cbegin(),
        lang_scope->m_sub_scopes.cend(),
    };
}
wo_lspv2_scope* wo_lspv2_scope_sub_scope_next(wo_lspv2_scope_iter* iter)
{
    if (iter->m_current_ns.has_value())
    {
        if (iter->m_current_ns.value() != iter->m_end_ns.value())
            return reinterpret_cast<wo_lspv2_scope*>(
                (iter->m_current_ns.value()++)->second->m_this_scope.get());
        else
        {
            iter->m_current_ns = nullopt;
            iter->m_end_ns = nullopt;
        }
    }

    if (iter->m_current != iter->m_end)
    {
        return reinterpret_cast<wo_lspv2_scope*>(
            (iter->m_current++)->get());
    }
    else
    {
        delete iter;
        return nullptr;
    }
}
wo_lspv2_scope_info* wo_lspv2_scope_get_info(wo_lspv2_scope* scope)
{
    lang_Scope* lang_scope = launder(reinterpret_cast<lang_Scope*>(scope));
    auto* result = new wo_lspv2_scope_info{
        lang_scope->is_namespace_scope()
            ? duplicate_c_string(lang_scope->m_belongs_to_namespace->m_name->c_str())
            : nullptr,
        lang_scope->m_scope_location.has_value(),
        {},
    };

    if (result->m_has_location)
    {
        auto& loc = lang_scope->m_scope_location.value();
        result->m_location.m_file_name = duplicate_c_string(loc.source_file->c_str());
        result->m_location.m_begin_location[0] = loc.begin_at.row;
        result->m_location.m_begin_location[1] = loc.begin_at.column;
        result->m_location.m_end_location[0] = loc.end_at.row;
        result->m_location.m_end_location[1] = loc.end_at.column;
    }

    return result;
}
void wo_lspv2_scope_info_free(wo_lspv2_scope_info* info)
{
    if (info->m_has_location)
        free((void*)info->m_location.m_file_name);

    delete info;
}

struct _wo_lspv2_symbol_iter
{
    using symbol_iter_t = decltype(lang_Scope::m_defined_symbols)::const_iterator;

    symbol_iter_t m_current;
    symbol_iter_t m_end;
    size_t m_local_index;
    bool m_unique_emitted;
};

wo_lspv2_symbol_iter* wo_lspv2_scope_symbol_iter(wo_lspv2_scope* scope)
{
    lang_Scope* lang_scope = launder(reinterpret_cast<lang_Scope*>(scope));
    return new _wo_lspv2_symbol_iter{
        lang_scope->m_defined_symbols.cbegin(),
        lang_scope->m_defined_symbols.cend(),
        0,
        false,
    };
}
wo_lspv2_symbol* wo_lspv2_scope_symbol_next(wo_lspv2_symbol_iter* iter)
{
    for (;;)
    {
        if (iter->m_current == iter->m_end)
        {
            delete iter;
            return nullptr;
        }

        const lang_DefinedSymbols& defined_symbols = iter->m_current->second;

        if (!iter->m_unique_emitted)
        {
            iter->m_unique_emitted = true;

            if (defined_symbols.m_unique_symbol.has_value())
                return reinterpret_cast<wo_lspv2_symbol*>(
                    defined_symbols.m_unique_symbol.value().get());
        }

        if (iter->m_local_index < defined_symbols.m_local_symbols.size())
            return reinterpret_cast<wo_lspv2_symbol*>(
                defined_symbols.m_local_symbols[iter->m_local_index++].get());

        ++iter->m_current;
        iter->m_local_index = 0;
        iter->m_unique_emitted = false;
    }
}
wo_lspv2_symbol_info* wo_lspv2_symbol_get_info(wo_lspv2_symbol* symbol)
{
    wo_lspv2_symbol_kind symbol_kind;
    size_t template_param_count = 0;
    wo_lspv2_template_param* template_params = nullptr;

    lang_Symbol* lang_symbol =
        launder(reinterpret_cast<lang_Symbol*>(symbol));

    switch (lang_symbol->m_symbol_kind)
    {
    case lang_Symbol::kind::VARIABLE:
        symbol_kind = WO_LSPV2_SYMBOL_VARIBALE;
        if (lang_symbol->m_is_template)
        {
            template_param_count = lang_symbol->m_template_value_instances->m_template_params.size();
            template_params = new wo_lspv2_template_param[template_param_count];
            size_t count = 0;
            for (auto& param : lang_symbol->m_template_value_instances->m_template_params)
            {
                auto& template_param = template_params[count++];

                template_param.m_kind =
                    param->m_marked_type.has_value()
                    ? WO_LSPV2_TEMPLATE_PARAM_CONSTANT
                    : WO_LSPV2_TEMPLATE_PARAM_TYPE
                    ;

                template_param.m_name = duplicate_c_string(param->m_param_name->c_str());
            }
        }
        break;
    case lang_Symbol::kind::TYPE_ALIAS:
        symbol_kind = WO_LSPV2_SYMBOL_ALIAS;
        if (lang_symbol->m_is_template)
        {
            template_param_count = lang_symbol->m_template_type_alias_instances->m_template_params.size();
            template_params = new wo_lspv2_template_param[template_param_count];
            size_t count = 0;
            for (auto& param : lang_symbol->m_template_type_alias_instances->m_template_params)
            {
                auto& template_param = template_params[count++];

                template_param.m_kind =
                    param->m_marked_type.has_value()
                    ? WO_LSPV2_TEMPLATE_PARAM_CONSTANT
                    : WO_LSPV2_TEMPLATE_PARAM_TYPE
                    ;

                template_param.m_name = duplicate_c_string(param->m_param_name->c_str());
            }
        }
        break;
    case lang_Symbol::kind::VALUE_ALIAS:
        symbol_kind = WO_LSPV2_SYMBOL_VALUE_ALIAS;
        if (lang_symbol->m_is_template)
        {
            template_param_count = lang_symbol->m_template_value_alias_instances->m_template_params.size();
            template_params = new wo_lspv2_template_param[template_param_count];
            size_t count = 0;
            for (auto& param : lang_symbol->m_template_value_alias_instances->m_template_params)
            {
                auto& template_param = template_params[count++];

                template_param.m_kind =
                    param->m_marked_type.has_value()
                    ? WO_LSPV2_TEMPLATE_PARAM_CONSTANT
                    : WO_LSPV2_TEMPLATE_PARAM_TYPE
                    ;

                template_param.m_name = duplicate_c_string(param->m_param_name->c_str());
            }
        }
        break;
    case lang_Symbol::kind::TYPE:
        symbol_kind = WO_LSPV2_SYMBOL_TYPE;
        if (lang_symbol->m_is_template)
        {
            template_param_count = lang_symbol->m_template_type_instances->m_template_params.size();
            template_params = new wo_lspv2_template_param[template_param_count];
            size_t count = 0;
            for (auto& param : lang_symbol->m_template_type_instances->m_template_params)
            {
                auto& template_param = template_params[count++];

                template_param.m_kind =
                    param->m_marked_type.has_value()
                    ? WO_LSPV2_TEMPLATE_PARAM_CONSTANT
                    : WO_LSPV2_TEMPLATE_PARAM_TYPE
                    ;

                template_param.m_name = duplicate_c_string(param->m_param_name->c_str());
            }
        }
        break;
    default:
        abort();
    }

    auto* result = new wo_lspv2_symbol_info{
        symbol_kind,
        duplicate_c_string(lang_symbol->m_name->c_str()),
        template_param_count,
        template_params,
        lang_symbol->m_symbol_declare_location.has_value(),
        {},
    };
    if (result->m_has_location)
    {
        auto& loc = lang_symbol->m_symbol_declare_location.value();
        result->m_location.m_file_name = duplicate_c_string(loc.source_file->c_str());
        result->m_location.m_begin_location[0] = loc.begin_at.row;
        result->m_location.m_begin_location[1] = loc.begin_at.column;
        result->m_location.m_end_location[0] = loc.end_at.row;
        result->m_location.m_end_location[1] = loc.end_at.column;
    }
    return result;
}
void wo_lspv2_symbol_info_free(wo_lspv2_symbol_info* info)
{
    free((void*)info->m_name);
    if (info->m_has_location)
        free((void*)info->m_location.m_file_name);
    if (info->m_template_params_count > 0)
    {
        for (size_t i = 0; i < info->m_template_params_count; i++)
            free((void*)info->m_template_params[i].m_name);

        delete[]info->m_template_params;
    }
    delete info;
}

struct _wo_lspv2_expr_collection_iter
{
    using source_expr_collection_iter_t =
        _wo_lspv2_source_meta::source_expr_collection_t::const_iterator;

    source_expr_collection_iter_t m_current;
    source_expr_collection_iter_t m_end;
};
struct _wo_lspv2_expr_collection
{
    wo_pstring_t m_file_name;
    const _wo_lspv2_source_meta::expr_location_map_t* m_expr_collection;
};
struct _wo_lspv2_expr_iter
{
    AstBase::location_t m_begin_location;
    AstBase::location_t m_end_location;

    _wo_lspv2_source_meta::expr_location_map_t::const_iterator m_current_collection;
    _wo_lspv2_source_meta::expr_location_map_t::const_iterator m_end_collection;

    _wo_lspv2_source_meta::expr_map_t::const_iterator m_most_front;
    _wo_lspv2_source_meta::expr_map_t::const_iterator m_post_current;
};

wo_lspv2_expr_collection_iter* wo_lspv2_meta_expr_collection_iter(
    wo_lspv2_source_meta* meta)
{
    return new wo_lspv2_expr_collection_iter{
        meta->m_source_expr_collection.begin(),
        meta->m_source_expr_collection.end(),
    };
}
wo_lspv2_expr_collection* /* null if end */ wo_lspv2_expr_collection_next(
    wo_lspv2_expr_collection_iter* iter)
{
    if (iter->m_current == iter->m_end)
    {
        delete iter;
        return nullptr;
    }
    else
    {
        auto collect_iter = iter->m_current++;
        return new wo_lspv2_expr_collection{
            collect_iter->first,
            &collect_iter->second,
        };
    }
}
void wo_lspv2_expr_collection_free(wo_lspv2_expr_collection* collection)
{
    delete collection;
}
wo_lspv2_expr_collection_info* wo_lspv2_expr_collection_get_info(
    wo_lspv2_expr_collection* collection)
{
    return new wo_lspv2_expr_collection_info{
        duplicate_c_string(collection->m_file_name->c_str()),
    };
}
void wo_lspv2_expr_collection_info_free(wo_lspv2_expr_collection_info* collection)
{
    free((void*)collection->m_file_name);
    delete collection;
}
wo_lspv2_expr_iter* /* null if not found */ wo_lspv2_expr_collection_get_by_range(
    wo_lspv2_expr_collection* collection,
    size_t begin_row,
    size_t begin_col,
    size_t end_row,
    size_t end_col)
{
    AstBase::location_t begin_location{ begin_row, begin_col };
    AstBase::location_t end_location{ end_row, end_col };

    auto begin_iter =
        collection->m_expr_collection->begin();
    auto upper_bound_iter =
        collection->m_expr_collection->upper_bound(begin_location);

    if (upper_bound_iter == begin_iter)
        return nullptr;

    return new wo_lspv2_expr_iter{
        begin_location,
        end_location,
        begin_iter,
        upper_bound_iter,
        begin_iter->second.lower_bound(AstBase::location_t{ end_row, end_col }),
        begin_iter->second.end(),
    };
}
wo_lspv2_expr* /* null if end */ wo_lspv2_expr_next(wo_lspv2_expr_iter* iter)
{
    if (iter == nullptr)
        return nullptr;

    if (iter->m_post_current == iter->m_most_front)
    {
        for (;;)
        {
            ++iter->m_current_collection;
            if (iter->m_current_collection == iter->m_end_collection)
            {
                delete iter;
                return nullptr;
            }

            iter->m_most_front = iter->m_current_collection->second.lower_bound(
                iter->m_begin_location);
            iter->m_post_current = iter->m_current_collection->second.end();

            if (iter->m_most_front != iter->m_post_current)
                break;
        }
    }

    return reinterpret_cast<wo_lspv2_expr*>(
        (--iter->m_post_current)->second);
}

wo_lspv2_expr_info* wo_lspv2_expr_get_info(wo_lspv2_expr* expr)
{
    AstBase* ast_base = launder(reinterpret_cast<AstBase*>(expr));
    lang_TypeInstance* type_instance = nullptr;
    lang_Symbol* variable_or_type_symbol = nullptr;
    bool is_value = true;
    wo_lspv2_constant* const_value = nullptr;

    vector<AstIdentifier::TemplateArgumentInstance>* template_instance_argument_list
        = nullptr;

    if (ast_base->node_type == AstBase::node_type_t::AST_TYPE_HOLDER)
    {
        AstTypeHolder* type_holder = static_cast<AstTypeHolder*>(ast_base);

        is_value = false;
        type_instance = type_holder->m_LANG_determined_type.value();

        if (type_holder->m_formal == AstTypeHolder::IDENTIFIER)
        {
            variable_or_type_symbol =
                type_holder->m_typeform.m_identifier->m_LANG_determined_symbol.value();

            if (type_holder->m_LANG_type_alias_instance_only_for_lspv2.has_value())
            {
                wo_assert(variable_or_type_symbol->m_symbol_kind == lang_Symbol::kind::TYPE_ALIAS);
                auto* alias_instance = type_holder->m_LANG_type_alias_instance_only_for_lspv2.value();

                if (alias_instance->m_instance_template_arguments.has_value())
                    template_instance_argument_list = &alias_instance->m_instance_template_arguments.value();
            }
            else if (type_instance->m_instance_template_arguments.has_value())
            {
                wo_assert(variable_or_type_symbol->m_symbol_kind == lang_Symbol::kind::TYPE);
                template_instance_argument_list = &type_instance->m_instance_template_arguments.value();
            }
        }
    }
    else
    {
        wo_assert(ast_base->node_type >= AstBase::node_type_t::AST_VALUE_begin
            && ast_base->node_type < AstBase::node_type_t::AST_VALUE_end);

        AstValueBase* value = static_cast<AstValueBase*>(ast_base);

        type_instance = value->m_LANG_determined_type.value();
        if (value->node_type == AstBase::node_type_t::AST_VALUE_VARIABLE)
        {
            auto* ast_value_variable = static_cast<AstValueVariable*>(value);
            if (ast_value_variable->m_LANG_variable_instance.has_value())
            {
                auto* variable_instance = ast_value_variable->m_LANG_variable_instance.value();
                variable_or_type_symbol = variable_instance->m_symbol;

                if (variable_instance->m_instance_template_arguments.has_value())
                    template_instance_argument_list =
                    &variable_instance->m_instance_template_arguments.value();
            }
        }

        if (value->m_evaled_const_value.has_value())
        {
            const_value = reinterpret_cast<wo_lspv2_constant*>(
                &value->m_evaled_const_value.value());
        }
    }

    size_t template_arguments_count = 0;
    wo_lspv2_template_argument* template_args = nullptr;
    if (template_instance_argument_list != nullptr)
    {
        template_arguments_count = template_instance_argument_list->size();
        template_args = new wo_lspv2_template_argument[template_arguments_count];

        size_t i = 0;
        for (auto& arg : *template_instance_argument_list)
        {
            auto& template_arg = template_args[i++];

            if (arg.m_constant.has_value())
            {
                template_arg.m_kind = WO_LSPV2_TEMPLATE_PARAM_CONSTANT;
                template_arg.m_constant_may_null = reinterpret_cast<wo_lspv2_constant*>(&arg.m_constant.value());
            }
            else
            {
                template_arg.m_kind = WO_LSPV2_TEMPLATE_PARAM_TYPE;
                template_arg.m_constant_may_null = nullptr;
            }

            template_arg.m_type =
                reinterpret_cast<wo_lspv2_type*>(arg.m_type);
        }
    }

    return new wo_lspv2_expr_info{
        reinterpret_cast<wo_lspv2_type*>(type_instance),
        wo_lspv2_location {
            duplicate_c_string(ast_base->source_location.source_file->c_str()),
            { ast_base->source_location.begin_at.row, ast_base->source_location.begin_at.column },
            { ast_base->source_location.end_at.row, ast_base->source_location.end_at.column },},
        variable_or_type_symbol == nullptr ? nullptr : reinterpret_cast<wo_lspv2_symbol*>(variable_or_type_symbol),
        is_value,
        const_value,
        template_arguments_count,
        template_args,
    };
}
void wo_lspv2_expr_info_free(wo_lspv2_expr_info* expr_info)
{
    free((void*)expr_info->m_location.m_file_name);
    delete[] expr_info->m_template_arguments;
    delete expr_info;
}

// Type API
wo_lspv2_type_info* wo_lspv2_type_get_info(
    wo_lspv2_type* type, wo_lspv2_source_meta* meta)
{
    lang_TypeInstance* type_instance =
        launder(reinterpret_cast<lang_TypeInstance*>(type));

    size_t template_arguments_count = 0;
    wo_lspv2_template_argument* template_args = nullptr;
    if (type_instance->m_instance_template_arguments.has_value())
    {
        auto& template_arguments = type_instance->m_instance_template_arguments.value();

        template_arguments_count = template_arguments.size();
        template_args = new wo_lspv2_template_argument[template_arguments_count];

        size_t i = 0;
        for (auto& arg : template_arguments)
        {
            auto& template_arg = template_args[i++];

            if (arg.m_constant.has_value())
            {
                template_arg.m_kind = WO_LSPV2_TEMPLATE_PARAM_CONSTANT;
                template_arg.m_constant_may_null = reinterpret_cast<wo_lspv2_constant*>(&arg.m_constant.value());
            }
            else
            {
                template_arg.m_kind = WO_LSPV2_TEMPLATE_PARAM_TYPE;
                template_arg.m_constant_may_null = nullptr;
            }
            template_arg.m_type =
                reinterpret_cast<wo_lspv2_type*>(arg.m_type);
        }
    }

    return new wo_lspv2_type_info{
        meta->m_langcontext_if_passed_grammar.value()->get_type_name(type_instance),
        reinterpret_cast<wo_lspv2_symbol*>(type_instance->m_symbol),
        template_arguments_count,
        template_args,
    };
}
void wo_lspv2_type_info_free(wo_lspv2_type_info* info)
{
    // This string stored in context, no need to free
    // free((void*)info->m_name);

    delete[]info->m_template_arguments;
    delete info;
}

wo_lspv2_type_struct_info* wo_lspv2_type_get_struct_info(
    wo_lspv2_type* type, wo_lspv2_source_meta* meta)
{
    (void)meta;

    lang_TypeInstance* type_instance =
        launder(reinterpret_cast<lang_TypeInstance*>(type));

    auto determined_type = type_instance->get_determined_type();
    if (determined_type.has_value())
    {
        auto* determined_type_instance = determined_type.value();
        if (determined_type_instance->m_base_type
            == lang_TypeInstance::DeterminedType::base_type::STRUCT)
        {
            auto* struct_type_detail =
                determined_type_instance->m_external_type_description.m_struct;

            wo_lspv2_type_struct_info* result = new wo_lspv2_type_struct_info{
                struct_type_detail->m_member_types.size(),
            };
            result->m_member_names = (const char**)malloc(
                sizeof(const char*) * result->m_member_count);
            result->m_member_types = (wo_lspv2_type**)malloc(
                sizeof(wo_lspv2_type*) * result->m_member_count);

            for (auto& [member, member_detail] : struct_type_detail->m_member_types)
            {
                result->m_member_names[member_detail.m_offset] =
                    duplicate_c_string(member->c_str());
                result->m_member_types[member_detail.m_offset] =
                    reinterpret_cast<wo_lspv2_type*>(
                        member_detail.m_member_type);
            }

            return result;
        }
    }
    return nullptr;
}

void wo_lspv2_type_struct_info_free(wo_lspv2_type_struct_info* info)
{
    for (size_t i = 0; i < info->m_member_count; i++)
    {
        free((void*)info->m_member_names[i]);
    }
    free((void*)info->m_member_names);
    free((void*)info->m_member_types);
    delete info;
}

struct _wo_lspv2_macro_iter
{
    using macro_iter_t = decltype(LangContext::m_macros)::const_iterator;
    macro_iter_t m_current;
    macro_iter_t m_end;
};

wo_lspv2_macro_iter* wo_lspv2_meta_macro_iter(wo_lspv2_source_meta* meta)
{
    if (meta->m_langcontext_if_passed_grammar.has_value())
    {
        auto& macro_list = meta->m_langcontext_if_passed_grammar.value()->m_macros;
        return new _wo_lspv2_macro_iter{
            macro_list.cbegin(),
            macro_list.cend(),
        };
    }
    return nullptr;
}
wo_lspv2_macro* /* null if end */ wo_lspv2_macro_next(wo_lspv2_macro_iter* iter)
{
    if (iter->m_current == iter->m_end)
    {
        delete iter;
        return nullptr;
    }
    else
    {
        return reinterpret_cast<wo_lspv2_macro*>(
            (iter->m_current++)->get());
    }
}
wo_lspv2_macro_info* wo_lspv2_macro_get_info(wo_lspv2_macro* macro)
{
    lang_Macro* lang_macro = launder(reinterpret_cast<lang_Macro*>(macro));
    return new wo_lspv2_macro_info{
        duplicate_c_string(lang_macro->m_name->c_str()),
        wo_lspv2_location{
            duplicate_c_string(lang_macro->m_location.source_file->c_str()),
            { lang_macro->m_location.begin_at.row, lang_macro->m_location.begin_at.column },
            { lang_macro->m_location.end_at.row, lang_macro->m_location.end_at.column },
        },
    };
}
void wo_lspv2_macro_info_free(wo_lspv2_macro_info* info)
{
    free((void*)info->m_name);
    free((void*)info->m_location.m_file_name);
    delete info;
}

wo_lspv2_constant_info* wo_lspv2_constant_get_info(
    wo_lspv2_constant* constant, wo_lspv2_source_meta* meta)
{
    const ConstantValue* cvalue =
        reinterpret_cast<const ConstantValue*>(constant);

    return new wo_lspv2_constant_info{
        duplicate_c_string(
            meta->m_langcontext_if_passed_grammar.value()->get_constant_str(
                *cvalue).c_str())
    };
}

void wo_lspv2_constant_info_free(wo_lspv2_constant_info* info)
{
    free(const_cast<char*>(info->m_expr));
    delete info;
}

// ==================== Semantic Tokens API ====================

namespace wo
{
namespace
{
struct _semantic_token_entry
{
    AstBase::source_location_t location;
    uint32_t token_type;
    uint32_t modifiers;
};

struct _semantic_token_key
{
    string file_name;
    size_t begin_row, begin_col, end_row, end_col;
    uint32_t token_type;
    bool operator<(const _semantic_token_key& other) const
    {
        if (file_name  != other.file_name)  return file_name  < other.file_name;
        if (begin_row  != other.begin_row)  return begin_row  < other.begin_row;
        if (begin_col  != other.begin_col)  return begin_col  < other.begin_col;
        if (end_row    != other.end_row)    return end_row    < other.end_row;
        if (end_col    != other.end_col)    return end_col    < other.end_col;
        return token_type < other.token_type;
    }
};

void _collect_token(
    vector<_semantic_token_entry>& tokens,
    set<_semantic_token_key>& seen,
    const AstBase::source_location_t& loc,
    uint32_t token_type, uint32_t modifiers)
{
    if (loc.source_file == nullptr)
        return;

    _semantic_token_key key{
        loc.source_file->c_str(),
        loc.begin_at.row, loc.begin_at.column,
        loc.end_at.row, loc.end_at.column,
        token_type };

    if (seen.insert(std::move(key)).second)
    {
        tokens.push_back({ loc, token_type, modifiers });
    }
}

void _collect_all_semantic_tokens(
    wo_lspv2_source_meta* meta,
    vector<_semantic_token_entry>& out_tokens)
{
    set<_semantic_token_key> seen;

    // Phase 1: expression collections
    for (auto& [file_name, expr_map] : meta->m_source_expr_collection)
    {
        for (auto& [begin_loc, end_map] : expr_map)
        {
            for (auto& [end_loc, ast_node] : end_map)
            {
                uint32_t token_type = WO_LSPV2_SEMANTIC_VARIABLE;

                if (ast_node->node_type == AstBase::node_type_t::AST_TYPE_HOLDER)
                {
                    token_type = WO_LSPV2_SEMANTIC_TYPE;
                }
                else if (ast_node->node_type >= AstBase::node_type_t::AST_VALUE_begin
                    && ast_node->node_type < AstBase::node_type_t::AST_VALUE_end)
                {
                    if (ast_node->node_type == AstBase::node_type_t::AST_VALUE_VARIABLE)
                    {
                        auto* var_node = static_cast<AstValueVariable*>(ast_node);
                        if (var_node->m_LANG_variable_instance.has_value())
                        {
                            switch (var_node->m_LANG_variable_instance.value()->m_symbol->m_symbol_kind)
                            {
                            case lang_Symbol::kind::TYPE:
                            case lang_Symbol::kind::TYPE_ALIAS:
                                token_type = WO_LSPV2_SEMANTIC_TYPE;
                                break;
                            default:
                                token_type = WO_LSPV2_SEMANTIC_VARIABLE;
                                break;
                            }
                        }
                    }
                    else
                    {
                        continue;
                    }
                }
                else
                {
                    continue;
                }

                _collect_token(out_tokens, seen,
                    ast_node->source_location, token_type, 0);
            }
        }
    }

    // Phase 2: macros
    wo_lspv2_macro_iter* macro_iter = wo_lspv2_meta_macro_iter(meta);
    if (macro_iter != nullptr)
    {
        for (;;)
        {
            wo_lspv2_macro* macro_handle = wo_lspv2_macro_next(macro_iter);
            if (macro_handle == nullptr)
                break;

            lang_Macro* lang_macro = launder(reinterpret_cast<lang_Macro*>(macro_handle));
            _collect_token(out_tokens, seen,
                lang_macro->m_location,
                WO_LSPV2_SEMANTIC_MACRO, WO_LSPV2_SEMANTIC_MOD_DECLARATION);
        }
    }

    sort(out_tokens.begin(), out_tokens.end(),
        [](const _semantic_token_entry& a, const _semantic_token_entry& b) {
            int cmp = a.location.source_file->compare(*b.location.source_file);
            if (cmp != 0) return cmp < 0;
            if (a.location.begin_at.row != b.location.begin_at.row)
                return a.location.begin_at.row < b.location.begin_at.row;
            return a.location.begin_at.column < b.location.begin_at.column;
        });
}

} // namespace
}

struct _wo_lspv2_semantic_token_iter
{
    vector<_semantic_token_entry> m_tokens;
    size_t m_index;
};

wo_lspv2_semantic_token_iter* wo_lspv2_meta_get_semantic_token_iter(
    wo_lspv2_source_meta* meta)
{
    if (!meta->m_langcontext_if_passed_grammar.has_value())
        return nullptr;

    auto* iter = new _wo_lspv2_semantic_token_iter();
    _collect_all_semantic_tokens(meta, iter->m_tokens);
    iter->m_index = 0;
    return iter;
}

wo_lspv2_semantic_token_info* wo_lspv2_semantic_token_next(
    wo_lspv2_semantic_token_iter* iter)
{
    if (iter->m_index >= iter->m_tokens.size())
    {
        delete iter;
        return nullptr;
    }

    auto& entry = iter->m_tokens[iter->m_index++];
    return new wo_lspv2_semantic_token_info{
        wo_lspv2_location{
            duplicate_c_string(entry.location.source_file->c_str()),
            { entry.location.begin_at.row, entry.location.begin_at.column },
            { entry.location.end_at.row, entry.location.end_at.column },
        },
        entry.token_type,
        entry.modifiers,
    };
}

void wo_lspv2_semantic_token_info_free(wo_lspv2_semantic_token_info* info)
{
    free((void*)info->m_location.m_file_name);
    delete info;
}

#endif

wo_lspv2_lexer* wo_lspv2_lexer_create(const char* src)
{
    // The lexer interns token text through the thread-local string pool
    // (wstring_pool::get_pstr), so a pool must be active on this thread for
    // the lifetime of the handle. Open one here and close it in
    // wo_lspv2_lexer_free. begin_new_pool()/end_pool() are refcounted, so this
    // is safe even when the caller already has a pool open (e.g. a REPL
    // session).
    wstring_pool::begin_new_pool();
    return reinterpret_cast<wo_lspv2_lexer*>(
        new lexer(
            nullopt,
            nullopt,
            make_unique<istringstream>(src),
            nullopt,
            WOORT_IRv2_DEBUG_NONE));
}
void wo_lspv2_lexer_free(wo_lspv2_lexer* lexer_handle)
{
    delete reinterpret_cast<lexer*>(lexer_handle);
    wstring_pool::end_pool();
}
wo_lspv2_token_info* wo_lspv2_lexer_peek(
    wo_lspv2_lexer* lexer_handle)
{
    lexer* lex = reinterpret_cast<lexer*>(lexer_handle);
    auto* token = lex->peek(false);

    return new wo_lspv2_token_info{
        (wo_lspv2_lexer_token)token->m_lex_type,
        duplicate_c_string_n(token->m_token_text->data(), token->m_token_text->size()),
        token->m_token_text->size(),
         wo_lspv2_location{
            nullptr,
            { token->m_token_begin[0], token->m_token_begin[1] },
            { token->m_token_end[0], token->m_token_end[1] },
        },
    };
}
void wo_lspv2_lexer_consume(wo_lspv2_lexer* lexer_handle)
{
    lexer* lex = reinterpret_cast<lexer*>(lexer_handle);

    lex->consume_forward();
}
void wo_lspv2_token_info_free(wo_lspv2_token_info* info)
{
    free(const_cast<void*>(info->m_token_serial));
    delete info;
}

const char* wo_lspv2_token_info_enstring(
    const void* p, size_t len)
{
    thread_local string str;
    char* _ens = woort_u8enstring(reinterpret_cast<const char*>(p), len, 0);
    str = _ens ? _ens : "";
    woort_free(_ens);
    return str.c_str();
}