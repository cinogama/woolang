#include "wo_afx.hpp"

// Lang-typed diagnose payloads (wo::diagnose::lang2): their render() needs
// the now-complete LangContext pulled in by wo_afx.hpp above.
#include "wo_lang_diagnose_lang.hpp"

namespace wo
{
    using namespace ast;
    using namespace std;
#ifndef WO_DISABLE_COMPILER

    string LangContext::_format_template_argument_list(lang_TemplateAstEvalStateBase* inst)
    {
        const vector<AstTemplateParam*>* template_params = &inst->m_symbol->template_params();

        string failed_template_arg_list;

        auto it_template_arg = inst->m_template_arguments.begin();
        const auto it_template_arg_end = inst->m_template_arguments.end();
        auto it_template_param = template_params->begin();
        const auto it_template_param_end = template_params->end();

        for (; it_template_arg != it_template_arg_end
            && it_template_param != it_template_param_end;
            ++it_template_param, ++it_template_arg)
        {
            if (!failed_template_arg_list.empty())
                failed_template_arg_list += ", ";

            failed_template_arg_list += *(*it_template_param)->m_param_name;
            failed_template_arg_list += " = ";

            if (it_template_arg->m_constant.has_value())
                failed_template_arg_list += "{"
                + get_constant_str(it_template_arg->m_constant.value())
                + ": "
                + get_type_name(it_template_arg->m_type)
                + "}";
            else
                failed_template_arg_list += get_type_name(it_template_arg->m_type);
        }

        return failed_template_arg_list;
    }

    string LangContext::_format_template_instance_name(lang_TemplateAstEvalStateBase* inst)
    {
        string instance_name = get_symbol_name(inst->m_symbol);
        string argument_list = _format_template_argument_list(inst);

        if (!argument_list.empty())
            instance_name += "<" + argument_list + ">";

        return instance_name;
    }

    void LangContext::_collect_failed_template_instance(
        lexer& lex, AstBase* node, lang_TemplateAstEvalStateBase* inst)
    {
        string failed_template_arg_list = _format_template_argument_list(inst);

        lex.record_lang_error(lexer::msglevel_t::error, node,
            diagnose::lang2::err_failed_reification_caused_by{failed_template_arg_list.c_str(), inst->m_symbol});

        // The same failed instance may be hit from several concretization
        // sites. Replay its stashed reason only for messages that are not
        // already part of the final report (the root frame); for the rest a
        // single brief note is enough.
        bool has_skipped_reported_error = false;
        for (const auto& error_message : inst->m_failed_error_for_this_instance.value())
        {
            if (lex.root_frame_already_has_message(error_message))
            {
                if (error_message.m_level == lexer::msglevel_t::error)
                    has_skipped_reported_error = true;
                continue;
            }
            // TODO: Describe the error support.
            lex.append_message(error_message).m_layer += error_message.m_layer + 1;
        }

#if 0
        if (has_skipped_reported_error)
            lex.record_lang_error(lexer::msglevel_t::infom, node,
                diagnose::lang1::info_failure_reason_already_reported{});
#endif
    }

    void LangContext::report_template_instance_dependency_chain(
        lexer& lex, PassProcessStackT& out_stack, lang_TemplateAstEvalStateBase* recursing_inst)
    {
        constexpr size_t MAX_DEPENDENCY_CHAIN_MESSAGES = 16;

        // Copy the live traversal stack and walk it bottom-up, i.e. in
        // dependency order, reporting the frames that explain how evaluation
        // reached the already-in-flight instance again.
        vector<AstBase*> frames_bottom_up;
        {
            auto stack_copy = out_stack;
            frames_bottom_up.reserve(stack_copy.size());
            for (; !stack_copy.empty(); stack_copy.pop())
                frames_bottom_up.push_back(stack_copy.top().m_ast_node);
        }

        size_t reported = 0;
        for (auto it = frames_bottom_up.rbegin();
            it != frames_bottom_up.rend() && reported < MAX_DEPENDENCY_CHAIN_MESSAGES;
            ++it)
        {
            auto* frame = *it;

            switch (frame->node_type)
            {
            case AstBase::AST_TEMPLATE_CONSTANT_TYPE_CHECK_IN_PASS1:
            {
                auto* checker = static_cast<AstTemplateConstantTypeCheckInPass1*>(frame);
                if (checker->m_template_instance == recursing_inst->m_ast)
                    lex.record_lang_error(lexer::msglevel_t::infom, checker->m_template_instance,
                        diagnose::lang1::info_dependency_chain_template_instance{_format_template_instance_name(recursing_inst)});
                else
                    lex.record_lang_error(lexer::msglevel_t::infom, frame,
                        diagnose::lang1::info_dependency_chain_other_template_instance{});
                ++reported;
                break;
            }
            case AstBase::AST_VALUE_FUNCTION:
            {
                auto* function = static_cast<AstValueFunction*>(frame);
                if (function->m_LANG_value_instance_to_update.has_value()
                    && function->m_LANG_value_instance_to_update.value()->m_symbol)
                    lex.record_lang_error(lexer::msglevel_t::infom, frame,
                        diagnose::lang2::info_dependency_chain_function{function->m_LANG_value_instance_to_update.value()});
                else
                    lex.record_lang_error(lexer::msglevel_t::infom, frame,
                        diagnose::lang1::info_dependency_chain_anonymous_function{});
                ++reported;
                break;
            }
            case AstBase::AST_WHERE_CONSTRAINTS:
            {
                lex.record_lang_error(lexer::msglevel_t::infom, frame,
                    diagnose::lang1::info_dependency_chain_where_constraints{});
                ++reported;
                break;
            }
            default:
                break;
            }
        }
    }

    namespace
    {
        bool check_template_argument_count_and_type(
            lexer& lex,
            AstBase* node,
            lang_Symbol::TemplateArgumentListT& template_arguments,
            const vector<AstTemplateParam*>& template_params)
        {
            if (template_arguments.size() == template_params.size())
                return true;

            if (template_arguments.size() < template_params.size())
            {
                // err_not_all_template_argument_determined has been raised.
                wo_assert(!lex.get_current_error_frame().empty());
            }
            else
            {
                lex.record_lang_error(lexer::msglevel_t::error, node,
                    diagnose::lang1::err_unexpected_template_count{template_params.size(), template_arguments.size()});
            }
            return false;
        }

        void entry_symbol_scope(LangContext* ctx, lang_Symbol* symbol)
        {
            bool has_enter_specify_scope = false;
            if (symbol->m_symbol_kind == lang_Symbol::kind::TYPE)
            {
                if (symbol->m_belongs_to_scope->is_namespace_scope())
                {
                    lang_Namespace* type_namespace = symbol->m_belongs_to_scope->m_belongs_to_namespace;
                    auto fnd = type_namespace->m_sub_namespaces.find(symbol->m_name);
                    if (fnd != type_namespace->m_sub_namespaces.end())
                    {
                        has_enter_specify_scope = true;
                        ctx->entry_spcify_scope(fnd->second->m_this_scope.get());
                    }
                }
            }

            if (!has_enter_specify_scope)
                ctx->entry_spcify_scope(symbol->m_belongs_to_scope);
        }

        void check_and_do_final_deduce_for_constant_template_argument(
            LangContext* ctx,
            lexer& lex,
            AstBase* node,
            lang_Symbol* symbol,
            lang_Symbol::TemplateArgumentListT& inout_template_arguments,
            const vector<AstTemplateParam*>& template_params)
        {
            if (inout_template_arguments.size() < template_params.size())
            {
                entry_symbol_scope(ctx, symbol);
                (void)ctx->begin_new_scope(nullopt);

                unordered_map<wo_pstring_t, AstIdentifier::TemplateArgumentInstance> deduce_result;

                // Define filled template arguments.
                auto inout_template_arguments_iter = inout_template_arguments.begin();
                const auto inout_template_arguments_iter_end = inout_template_arguments.end();
                auto template_params_iter = template_params.begin();

                for (; inout_template_arguments_iter != inout_template_arguments_iter_end;
                    ++inout_template_arguments_iter, ++template_params_iter)
                {
                    auto& argument = *inout_template_arguments_iter;
                    auto* params = *template_params_iter;
                    //err_this_template_arg_should_not_be_nothing

                    if (argument.m_constant.has_value())
                    {
                        if (!params->m_marked_type.has_value())
                            lex.record_lang_error(lexer::msglevel_t::error, params,
                                diagnose::lang1::err_this_template_arg_should_be_type{});
                        else if (symbol->m_symbol_kind == lang_Symbol::kind::VARIABLE
                            && argument.m_type->m_symbol == ctx->m_origin_types.m_nothing.m_symbol)
                        {
                            lex.record_lang_error(lexer::msglevel_t::error, params,
                                diagnose::lang1::err_this_template_arg_should_be_type{});
                        }
                    }
                    else
                    {
                        if (params->m_marked_type.has_value())
                            lex.record_lang_error(lexer::msglevel_t::error, params,
                                diagnose::lang1::err_this_template_arg_should_be_const{});
                    }

                    (void)ctx->fast_create_one_template_type_alias_and_constant_in_current_scope(
                        params->m_param_name, argument);

                    deduce_result.insert(make_pair(params->m_param_name, argument));
                }

                auto template_params_iter_end = template_params.end();

                vector<AstTemplateParam*> pending_template_params;

                for (; template_params_iter != template_params_iter_end; ++template_params_iter)
                    pending_template_params.push_back(*template_params_iter);

                if (ctx->template_argument_deduction_from_constant(
                    lex, template_params, pending_template_params, &deduce_result))
                {
                    inout_template_arguments.clear();

                    for (auto* param : template_params)
                    {
                        auto fnd = deduce_result.find(param->m_param_name);
                        if (fnd != deduce_result.end())
                            inout_template_arguments.emplace_back(fnd->second);
                    }
                }

                if (inout_template_arguments.size() != template_params.size())
                {
                    string pending_type_list;
                    bool first_param = true;

                    for (auto* param : template_params)
                    {
                        auto fnd = deduce_result.find(param->m_param_name);
                        if (fnd == deduce_result.end())
                        {
                            if (!first_param)
                                pending_type_list += ", ";
                            else
                                first_param = false;

                            pending_type_list += *param->m_param_name;
                        }
                    }

                    lex.record_lang_error(lexer::msglevel_t::error, node,
                        diagnose::lang2::err_not_all_template_argument_determined{pending_type_list.c_str()});
                }


                ctx->end_last_scope();
                ctx->end_last_scope();
            }
        }
    }

    optional<lang_TemplateAstEvalStateBase*> LangContext::begin_eval_template_ast(
        lexer& lex,
        AstBase* node,
        lang_Symbol* templating_symbol,
        lang_Symbol::TemplateArgumentListT&& template_arguments,
        PassProcessStackT& out_stack,
        bool* out_continue_process_flag)
    {
        wo_assert(templating_symbol->m_is_template);

        lang_TemplateAstEvalStateBase* result;
        const vector<AstTemplateParam*>* template_params;

        lex.begin_trying_block();

        switch (templating_symbol->m_symbol_kind)
        {
        case lang_Symbol::kind::VARIABLE:
        {
            auto& template_variable_prefab = templating_symbol->m_template_value_instances;
            check_and_do_final_deduce_for_constant_template_argument(
                this,
                lex,
                node,
                templating_symbol,
                template_arguments,
                template_variable_prefab->m_template_params);

            auto* template_eval_state_instance =
                template_variable_prefab->find_or_create_template_instance(
                    template_arguments);

            if (template_eval_state_instance->m_ast->node_type == AstBase::AST_VALUE_FUNCTION)
            {
                AstValueFunction* function = static_cast<AstValueFunction*>(
                    template_eval_state_instance->m_ast);

                function->m_LANG_value_instance_to_update =
                    template_eval_state_instance->m_value_instance.get();
                function->m_LANG_in_template_reification_context = true;
            }

            result = template_eval_state_instance;
            template_params = &template_variable_prefab->m_template_params;
            break;
        }
        case lang_Symbol::kind::TYPE_ALIAS:
        {
            auto& template_alias_prefab = templating_symbol->m_template_type_alias_instances;
            check_and_do_final_deduce_for_constant_template_argument(
                this,
                lex,
                node,
                templating_symbol,
                template_arguments,
                template_alias_prefab->m_template_params);

            auto* template_eval_state_instance =
                template_alias_prefab->find_or_create_template_instance(
                    template_arguments);

            result = template_eval_state_instance;
            template_params = &template_alias_prefab->m_template_params;
            break;
        }
        case lang_Symbol::kind::VALUE_ALIAS:
        {
            auto& template_value_alias_prefab =
                templating_symbol->m_template_value_alias_instances;
            check_and_do_final_deduce_for_constant_template_argument(
                this,
                lex,
                node,
                templating_symbol,
                template_arguments,
                template_value_alias_prefab->m_template_params);

            auto* template_eval_state_instance =
                template_value_alias_prefab->find_or_create_template_instance(
                    template_arguments);

            result = template_eval_state_instance;
            template_params = &template_value_alias_prefab->m_template_params;
            break;
        }
        case lang_Symbol::kind::TYPE:
        {
            auto& template_type_prefab = templating_symbol->m_template_type_instances;
            check_and_do_final_deduce_for_constant_template_argument(
                this,
                lex,
                node,
                templating_symbol,
                template_arguments,
                template_type_prefab->m_template_params);

            auto* template_eval_state_instance =
                template_type_prefab->find_or_create_template_instance(
                    template_arguments);

            result = template_eval_state_instance;
            template_params = &template_type_prefab->m_template_params;
            break;
        }
        default:
            wo_error("Unexpected symbol kind");
            lex.end_trying_block();
            return nullopt;
        }

        result->m_template_arguments = template_arguments;
        *out_continue_process_flag = false;

        switch (result->m_state)
        {
        case lang_TemplateAstEvalStateValue::state::EVALUATED:
            lex.end_trying_block();
            break;
        case lang_TemplateAstEvalStateValue::state::FAILED:
        {
            lex.end_trying_block();

            _collect_failed_template_instance(lex, node, result);
            return nullopt;
        }
        case lang_TemplateAstEvalStateValue::state::EVALUATING:
        {
            lex.end_trying_block();

            if (templating_symbol->m_symbol_kind == lang_Symbol::kind::VARIABLE)
            {
                // For function, recursive template instance is allowed.
                auto* template_eval_state_instance = static_cast<lang_TemplateAstEvalStateValue*>(result);
                if (template_eval_state_instance->m_value_instance->m_determined_type.has_value())
                    // Type has been determined, no need to evaluate again.
                    return result;
            }
            else if (templating_symbol->m_symbol_kind == lang_Symbol::kind::TYPE)
            {
                // For type, it's type instance has been determined, no need to evaluate again.
                // auto* template_eval_state_instance = static_cast<lang_TemplateAstEvalStateType*>(result);
                return result;
            }
            // NOTE: Donot modify eval state here.
            //  Some case like `is pending` may meet this error but it's not a real error.
            lex.record_lang_error(lexer::msglevel_t::error, node,
                diagnose::lang1::err_recursive_template_instance{_format_template_instance_name(result)});
            report_template_instance_dependency_chain(lex, out_stack, result);
            return nullopt;
        }
        case lang_TemplateAstEvalStateValue::state::UNPROCESSED:
            result->m_state = lang_TemplateAstEvalStateValue::state::EVALUATING;
            *out_continue_process_flag = true;

            // Entry the scope where template variable defined.
            entry_symbol_scope(this, templating_symbol);
            (void)begin_new_scope(nullopt); // Begin new scope for defining template type alias.

            // ATTENTION: LIMIT TEMPLATE INSTANCE SYMBOL VISIBILITY!
            auto* current_scope = get_current_scope();
            current_scope->m_visibility_from_edge_for_template_check =
                templating_symbol->m_symbol_edge;

            AstTemplateConstantTypeCheckInPass1* checker =
                new AstTemplateConstantTypeCheckInPass1(result->m_ast);

            if (!check_template_argument_count_and_type(lex, node, template_arguments, *template_params)
                || !fast_check_and_create_template_type_alias_and_constant_in_current_scope(
                    lex,
                    templating_symbol->m_symbol_kind == lang_Symbol::kind::VARIABLE,
                    *template_params,
                    template_arguments,
                    checker))
            {
                failed_eval_template_ast(lex, node, result);
                return nullopt;
            }
            else
                WO_CONTINUE_PROCESS(checker);

            break;
        }
        return result;
    }

    void LangContext::finish_eval_template_ast(
        lexer& lex, lang_TemplateAstEvalStateBase* template_eval_instance)
    {
        wo_assert(template_eval_instance->m_state == lang_TemplateAstEvalStateBase::state::EVALUATING);
        auto* templating_symbol = template_eval_instance->m_symbol;;

        // Continue template evaluating.
        end_last_scope(); // Leave temporary scope for template type alias.
        end_last_scope(); // Leave scope where template variable defined.

        wo_assert(lex.get_current_error_frame().empty());
        lex.end_trying_block();

        switch (templating_symbol->m_symbol_kind)
        {
        case lang_Symbol::kind::VARIABLE:
        {
            lang_TemplateAstEvalStateValue* template_eval_instance_value =
                static_cast<lang_TemplateAstEvalStateValue*>(template_eval_instance);

            AstValueBase* ast_value = static_cast<AstValueBase*>(
                template_eval_instance_value->m_ast);

            auto* new_template_variable_instance =
                template_eval_instance_value->m_value_instance.get();

            new_template_variable_instance->m_determined_type =
                ast_value->m_LANG_determined_type.value();

            if (!new_template_variable_instance->m_mutable)
                new_template_variable_instance->try_determine_const_value(ast_value);

            template_eval_instance_value->m_state =
                lang_TemplateAstEvalStateValue::state::EVALUATED;

            lang_Symbol* template_instance_variable_symbol = template_eval_instance_value->m_symbol;
            wo_assert(
                template_instance_variable_symbol->m_symbol_kind == lang_Symbol::kind::VARIABLE
                && template_instance_variable_symbol->m_is_template);

            template_instance_variable_symbol->m_template_value_instances->
                m_finished_instance_list.push_back(template_eval_instance_value);

            // Track for the pre-passir sweep: in REPL mode the pattern-
            // declaration AST may live in a prior eval's tree, so the passir
            // pattern handler won't visit this instance. process() uses this
            // list to allocate IR storage for such instances before the main
            // passir traversal. Only tracked in REPL mode (the sole consumer
            // of this list).
            if (m_repl_context.has_value())
            {
                m_repl_context.value()->m_newly_evaluated_template_value_instances.push_back(
                    template_eval_instance_value);
            }

            template_eval_instance_value->m_value_instance->check_and_reset_const_if_func_captured();
            break;
        }
        case lang_Symbol::kind::TYPE_ALIAS:
        {
            lang_TemplateAstEvalStateTypeAlias* template_eval_instance_alias =
                static_cast<lang_TemplateAstEvalStateTypeAlias*>(template_eval_instance);

            AstTypeHolder* ast_type = static_cast<AstTypeHolder*>(
                template_eval_instance_alias->m_ast);

            auto* new_template_alias_instance =
                template_eval_instance_alias->m_type_alias_instance.get();

            new_template_alias_instance->m_determined_type = ast_type->m_LANG_determined_type;
            wo_assert(new_template_alias_instance->m_determined_type.has_value());

            template_eval_instance_alias->m_state =
                lang_TemplateAstEvalStateTypeAlias::state::EVALUATED;

            break;
        }
        case lang_Symbol::kind::VALUE_ALIAS:
        {
            lang_TemplateAstEvalStateValueAlias* template_eval_instance_value_alias =
                static_cast<lang_TemplateAstEvalStateValueAlias*>(template_eval_instance);

            AstIdentifier* ast_identifier = static_cast<AstIdentifier*>(
                template_eval_instance_value_alias->m_ast);

            lang_Symbol* target_symbol =
                ast_identifier->m_LANG_determined_symbol.value();

            wo_assert(target_symbol->m_symbol_kind == lang_Symbol::kind::VARIABLE);

            template_eval_instance_value_alias->m_value_alias_instance->m_determined_symbol =
                target_symbol;

            template_eval_instance_value_alias->m_state =
                lang_TemplateAstEvalStateValueAlias::state::EVALUATED;

            break;
        }
        case lang_Symbol::kind::TYPE:
        {
            lang_TemplateAstEvalStateType* template_eval_instance_type =
                static_cast<lang_TemplateAstEvalStateType*>(template_eval_instance);

            AstTypeHolder* ast_type = static_cast<AstTypeHolder*>(
                template_eval_instance_type->m_ast);

            auto* new_template_type_instance =
                template_eval_instance_type->m_type_instance.get();

            // The base of a declared type is immutable, as in AstTypeDeclare.
            new_template_type_instance->determine_base_type_by_another_type(
                immutable_type(ast_type->m_LANG_determined_type.value()));

            template_eval_instance_type->m_state =
                lang_TemplateAstEvalStateType::state::EVALUATED;

            break;
        }
        default:
            wo_error("Unexpected symbol kind");
            break;
        }
    }

    void LangContext::failed_eval_template_ast(
        lexer& lex, AstBase* node, lang_TemplateAstEvalStateBase* template_eval_instance)
    {
        // Child failed, we need pop the scope anyway.
        end_last_scope(); // Leave temporary scope for template type alias.
        end_last_scope(); // Leave scope where template variable defined.

        template_eval_instance->m_state = lang_TemplateAstEvalStateBase::state::FAILED;

        wo_assert(!lex.get_current_error_frame().empty());

        template_eval_instance->m_failed_error_for_this_instance.emplace(
            std::move(lex.get_current_error_frame()));

        lex.end_trying_block();

        const size_t current_error_frame_layer = lex.get_error_frame_layer();
        for (auto& error_message : template_eval_instance->m_failed_error_for_this_instance.value())
            error_message.m_layer -= current_error_frame_layer;

        _collect_failed_template_instance(lex, node, template_eval_instance);
    }

    bool LangContext::template_arguments_deduction_extraction_with_constant(
        AstValueBase* accept_constant_formal,
        lang_TypeInstance* applying_type_instance,
        const ConstantValue& constant_instance,
        const vector<AstTemplateParam*>& pending_template_params,
        unordered_map<wo_pstring_t, AstIdentifier::TemplateArgumentInstance>* out_determined_template_arg_pair)
    {
        switch (accept_constant_formal->node_type)
        {
        case AstBase::AST_VALUE_VARIABLE:
        {
            AstValueVariable* variable = static_cast<AstValueVariable*>(accept_constant_formal);
            if (variable->m_identifier->m_formal == AstIdentifier::identifier_formal::FROM_CURRENT
                && variable->m_identifier->m_scope.empty())
            {
                auto fnd = find_if(
                    pending_template_params.begin(),
                    pending_template_params.end(),
                    [variable](AstTemplateParam* p)
                    {
                        return p->m_param_name == variable->m_identifier->m_name
                            && p->m_marked_type.has_value() /* Is not constant */;
                    });

                if (fnd != pending_template_params.end())
                {
                    // Got it!
                    AstTemplateParam* template_param = *fnd;

                    out_determined_template_arg_pair->insert(
                        make_pair(
                            template_param->m_param_name,
                            AstIdentifier::TemplateArgumentInstance(
                                applying_type_instance,
                                constant_instance)));
                }
            }
            break;
        }
        default:
            // Not support other formal now.
            break;
        }
        return true;
    }

    bool LangContext::template_argument_deduction_from_constant(
        lexer& lex,
        const vector<AstTemplateParam*>& template_params,
        const vector<AstTemplateParam*>& pending_template_params,
        unordered_map<wo_pstring_t, AstIdentifier::TemplateArgumentInstance>* inout_determined_template_arg_pair)
    {
        for (auto* param : template_params)
        {
            auto fnd = inout_determined_template_arg_pair->find(param->m_param_name);
            if (fnd != inout_determined_template_arg_pair->end())
            {
                auto& argument = fnd->second;

                if (argument.m_constant.has_value() && param->m_marked_type.has_value())
                {
                    if (!template_arguments_deduction_extraction_with_type(
                        lex,
                        param->m_marked_type.value(),
                        argument.m_type,
                        pending_template_params,
                        inout_determined_template_arg_pair))
                        return false;
                }
            }
        }
        return true;
    }
    bool LangContext::template_arguments_deduction_extraction_with_type(
        lexer& lex,
        const AstTypeHolder* accept_type_formal,
        lang_TypeInstance* applying_type_instance,
        const vector<AstTemplateParam*>& pending_template_params,
        unordered_map<wo_pstring_t, AstIdentifier::TemplateArgumentInstance>* out_determined_template_arg_pair)
    {
        switch (accept_type_formal->m_formal)
        {
        case AstTypeHolder::IDENTIFIER:
        {
            auto* identifier = accept_type_formal->m_typeform.m_identifier;

            switch (identifier->m_formal)
            {
            case AstIdentifier::identifier_formal::FROM_TYPE:
                // Not support.
                return true;
            case AstIdentifier::identifier_formal::FROM_CURRENT:
                // Current identifier might be template need to be pick.
                if (identifier->m_scope.empty())
                {
                    // TODO: Support HKT?
                    // PERFECT! We got the type we need.

                    auto fnd = find_if(
                        pending_template_params.begin(),
                        pending_template_params.end(),
                        [identifier](AstTemplateParam* p)
                        {
                            return p->m_param_name == identifier->m_name
                                && !p->m_marked_type.has_value() /* Is not constant */;
                        });

                    if (fnd != pending_template_params.end())
                    {
                        // Got it!
                        AstTemplateParam* template_param = *fnd;

                        switch (accept_type_formal->m_mutable_mark)
                        {
                        case AstTypeHolder::mutable_mark::MARK_AS_MUTABLE:
                            if (applying_type_instance->is_mutable())
                            {
                                // mut T <= mut Tinstance: T = Tinstance
                                out_determined_template_arg_pair->insert(
                                    make_pair(template_param->m_param_name, immutable_type(applying_type_instance)));
                            }
                            // Bad, continue;
                            break;
                        case AstTypeHolder::mutable_mark::MARK_AS_IMMUTABLE:
                            if (applying_type_instance->is_mutable())
                            {
                                // immut T <X= mut Tinstance: Bad
                                lex.record_lang_error(lexer::msglevel_t::error, accept_type_formal,
                                    diagnose::lang2::err_unacceptable_mutable{applying_type_instance});

                                return false;
                            }
                            /* Fall through */
                            [[fallthrough]];
                        case AstTypeHolder::mutable_mark::NONE:
                            out_determined_template_arg_pair->insert(
                                make_pair(template_param->m_param_name, applying_type_instance));
                            break;
                        default:
                            wo_error("Unexpected mutable mark");
                        }
                        goto _label_fake_hkt_trying_template;
                    }

                    // A parameter determined already (written at the
                    // reference, or deduced from what was passed earlier)
                    // constrains nothing here. Whether what is passed fits it
                    // is checked once the template is instantiated.
                    if (out_determined_template_arg_pair->find(identifier->m_name)
                        != out_determined_template_arg_pair->end())
                        goto _label_fake_hkt_trying_template;
                }
                /* FALL THROUGH */
                [[fallthrough]];
            case AstIdentifier::identifier_formal::FROM_GLOBAL:
                do
                {
                    // Try determin symbol:
                    bool ambiguous = false;
                    if (!find_symbol_in_current_scope(lex, identifier, &ambiguous))
                    {
                        lex.record_lang_error(lexer::msglevel_t::error, accept_type_formal,
                            diagnose::lang1::err_unfound_type_named{identifier->m_name->c_str()});

                        // Not found or ambiguous.
                        return false;
                    }
                    else if (ambiguous)
                        // Ambiguous.
                        return false;

                    auto* determined_type_symbol = identifier->m_LANG_determined_symbol.value();
                    switch (determined_type_symbol->m_symbol_kind)
                    {
                    case lang_Symbol::kind::TYPE:
                        break;
                    case lang_Symbol::kind::TYPE_ALIAS:
                    {
                        if (determined_type_symbol->m_is_template)
                            // Not support;
                            return true;

                        if (!determined_type_symbol->m_type_alias_instance->m_determined_type.has_value())
                            // Not determined yet.
                            return true;

                        determined_type_symbol = determined_type_symbol
                            ->m_type_alias_instance->m_determined_type.value()->m_symbol;

                        break;
                    }
                    default:
                        wo_error("Unexpected symbol kind");
                    }

                    if (determined_type_symbol != applying_type_instance->m_symbol)
                        // Not match!
                        return true;

                } while (0);

            _label_fake_hkt_trying_template:
                // Walk through template arguments.
                if (identifier->m_template_arguments.has_value()
                    && applying_type_instance->m_instance_template_arguments.has_value())
                {
                    // Has template, check if applying_type_instance match.
                    auto& identifier_template_arguments =
                        identifier->m_template_arguments.value();
                    auto& instance_template_arguments =
                        applying_type_instance->m_instance_template_arguments.value();

                    auto it_identifier = identifier_template_arguments.begin();
                    const auto it_identifier_end = identifier_template_arguments.end();

                    auto it_instance = instance_template_arguments.begin();
                    const auto it_instance_end = instance_template_arguments.end();

                    bool all_ok = true;
                    for (; it_identifier != it_identifier_end && it_instance != it_instance_end;
                        ++it_identifier, ++it_instance)
                    {
                        all_ok = template_arguments_deduction_extraction_with_formal(
                            lex,
                            *it_identifier,
                            *it_instance,
                            pending_template_params,
                            out_determined_template_arg_pair) && all_ok;
                    }

                    if (!all_ok)
                        return false;
                }
            }

            return true;
        }
        case AstTypeHolder::TYPEOF:
        case AstTypeHolder::UNDERLYING:
            // Junk! I cannot do any thing!
            return true;
        case AstTypeHolder::FUNCTION:
        {
            if (applying_type_instance->m_symbol != m_origin_types.m_function)
                // User define type;
                return true;

            auto& function = accept_type_formal->m_typeform.m_function;
            auto instance_type_determined_base_may_null = applying_type_instance->get_determined_type();
            if (!instance_type_determined_base_may_null.has_value())
                // Not determined yet.
                return true;

            auto* instance_type_determined_base = instance_type_determined_base_may_null.value();
            if (instance_type_determined_base->m_base_type != lang_TypeInstance::DeterminedType::FUNCTION)
                // Not function.
                return true;

            auto* instance_type_determined_base_fn =
                instance_type_determined_base->m_external_type_description.m_function;

            if (function.m_is_variadic != instance_type_determined_base_fn->m_is_variadic
                || function.m_parameters.size() != instance_type_determined_base_fn->m_param_types.size())
                // Not match.
                return true;

            auto it_fn_param = function.m_parameters.begin();
            auto it_instance_param = instance_type_determined_base_fn->m_param_types.begin();
            auto it_fn_param_end = function.m_parameters.end();

            bool all_ok = true;
            for (; it_fn_param != it_fn_param_end; ++it_fn_param, ++it_instance_param)
            {
                all_ok = template_arguments_deduction_extraction_with_type(
                    lex,
                    *it_fn_param,
                    *it_instance_param,
                    pending_template_params,
                    out_determined_template_arg_pair) && all_ok;
            }

            all_ok = template_arguments_deduction_extraction_with_type(
                lex,
                function.m_return_type,
                instance_type_determined_base_fn->m_return_type,
                pending_template_params,
                out_determined_template_arg_pair) && all_ok;

            return all_ok;
        }
        case AstTypeHolder::STRUCTURE:
        {
            if (applying_type_instance->m_symbol != m_origin_types.m_struct)
                // User define type;
                return true;

            auto& structure = accept_type_formal->m_typeform.m_structure;
            auto instance_type_determined_base_may_null = applying_type_instance->get_determined_type();
            if (!instance_type_determined_base_may_null.has_value())
                // Not determined yet.
                return true;

            auto* instance_type_determined_base = instance_type_determined_base_may_null.value();
            if (instance_type_determined_base->m_base_type != lang_TypeInstance::DeterminedType::STRUCT)
                // Not structure.
                return true;

            auto* instance_type_determined_base_struct =
                instance_type_determined_base->m_external_type_description.m_struct;

            if (structure.m_fields.size() != instance_type_determined_base_struct->m_member_types.size())
                // Not match.
                return true;

            vector<pair<AstTypeHolder*, lang_TypeInstance*>>
                member_type_instance_pairs;

            int64_t member_index = 0;
            for (auto& field : structure.m_fields)
            {
                auto fnd = instance_type_determined_base_struct->m_member_types.find(field->m_name);
                if (fnd == instance_type_determined_base_struct->m_member_types.end())
                    // Not match.
                    return true;

                if (member_index != fnd->second.m_offset)
                    // Not match.
                    return true;

                member_type_instance_pairs.push_back(
                    make_pair(field->m_type, fnd->second.m_member_type));

                ++member_index;
            }

            bool all_ok = true;
            for (auto& member_type_instance_pair : member_type_instance_pairs)
            {
                all_ok = template_arguments_deduction_extraction_with_type(
                    lex,
                    member_type_instance_pair.first,
                    member_type_instance_pair.second,
                    pending_template_params,
                    out_determined_template_arg_pair) && all_ok;
            }

            return all_ok;
        }
        case AstTypeHolder::TUPLE:
        {
            if (applying_type_instance->m_symbol != m_origin_types.m_tuple)
                // User define type;
                return true;

            auto& tuple = accept_type_formal->m_typeform.m_tuple;
            auto instance_type_determined_base_may_null = applying_type_instance->get_determined_type();
            if (!instance_type_determined_base_may_null.has_value())
                // Not determined yet.
                return true;

            auto* instance_type_determined_base = instance_type_determined_base_may_null.value();
            if (instance_type_determined_base->m_base_type != lang_TypeInstance::DeterminedType::TUPLE)
                // Not tuple.
                return true;

            auto* instance_type_determined_base_tuple =
                instance_type_determined_base->m_external_type_description.m_tuple;

            if (tuple.m_fields.size() != instance_type_determined_base_tuple->m_element_types.size())
                // Not match.
                return true;

            auto it_tuple_field = tuple.m_fields.begin();
            auto it_instance_field = instance_type_determined_base_tuple->m_element_types.begin();
            auto it_tuple_field_end = tuple.m_fields.end();

            bool all_ok = true;
            for (; it_tuple_field != it_tuple_field_end; ++it_tuple_field, ++it_instance_field)
            {
                all_ok = template_arguments_deduction_extraction_with_type(
                    lex,
                    *it_tuple_field,
                    *it_instance_field,
                    pending_template_params,
                    out_determined_template_arg_pair) && all_ok;
            }

            return all_ok;
        }
        case AstTypeHolder::UNION:
            // That's will never happend.
            /* FALL THROUGH! */
            [[fallthrough]];
        default:
            wo_error("unknown typeholder formal.");
        }
    }

    bool LangContext::template_arguments_deduction_extraction_with_formal(
        lexer& lex,
        const AstTemplateArgument* accept_template_param_formal,
        const AstIdentifier::TemplateArgumentInstance& applying_template_argument_instance,
        const vector<AstTemplateParam*>& pending_template_params,
        unordered_map<wo_pstring_t, AstIdentifier::TemplateArgumentInstance>* out_determined_template_arg_pair)
    {
        if (accept_template_param_formal->is_type()
            != !applying_template_argument_instance.m_constant.has_value())
        {
            // No need to report error.
            return true;
        }
        else
        {
            if (accept_template_param_formal->is_type())
            {
                return template_arguments_deduction_extraction_with_type(
                    lex,
                    accept_template_param_formal->get_type(),
                    applying_template_argument_instance.m_type,
                    pending_template_params,
                    out_determined_template_arg_pair);
            }
            else
            {
                return template_arguments_deduction_extraction_with_constant(
                    accept_template_param_formal->get_constant(),
                    applying_template_argument_instance.m_type,
                    applying_template_argument_instance.m_constant.value(),
                    pending_template_params,
                    out_determined_template_arg_pair);
            }
        }
    }

    bool LangContext::check_type_may_dependence_template_parameters(
        const AstTypeHolder* accept_template_argument_formal,
        const vector<AstTemplateParam*>& pending_template_params)
    {
        vector<bool> template_mask(pending_template_params.size(), false);

        accept_template_argument_formal->_check_if_template_exist_in(
            pending_template_params, template_mask);

        for (bool b : template_mask)
        {
            if (b)
                return true;
        }
        return false;
    }
    bool LangContext::check_constant_may_dependence_template_parameters(
        const AstValueBase* accept_template_argument_formal,
        const vector<AstTemplateParam*>& pending_template_params)
    {
        vector<bool> template_mask(pending_template_params.size(), false);

        accept_template_argument_formal->_check_if_template_exist_in(
            pending_template_params, template_mask);

        for (bool b : template_mask)
        {
            if (b)
                return true;
        }
        return false;
    }

    bool LangContext::check_formal_may_dependence_template_parameters(
        const AstTemplateArgument* accept_template_argument_formal,
        const vector<AstTemplateParam*>& pending_template_params)
    {

        if (accept_template_argument_formal->is_type())
            return check_type_may_dependence_template_parameters(
                accept_template_argument_formal->get_type(), pending_template_params);
        else
            return check_constant_may_dependence_template_parameters(
                accept_template_argument_formal->get_constant(), pending_template_params);
    }

    void LangContext::template_function_deduction_extraction_with_complete_type(
        lexer& lex,
        AstValueFunction* function_define,
        const vector<optional<lang_TypeInstance*>>& argument_types,
        const optional<lang_TypeInstance*>& return_type,
        const vector<AstTemplateParam*>& pending_template_params,
        unordered_map<wo_pstring_t, AstIdentifier::TemplateArgumentInstance>* out_determined_template_arg_pair
    )
    {
        if (function_define->m_marked_return_type.has_value()
            && return_type.has_value())
        {
            template_arguments_deduction_extraction_with_type(
                lex,
                function_define->m_marked_return_type.value(),
                return_type.value(),
                pending_template_params,
                out_determined_template_arg_pair);
        }

        auto it_arg_type = argument_types.begin();
        auto it_arg_type_end = argument_types.end();
        auto it_fn_param = function_define->m_parameters.begin();
        auto it_fn_param_end = function_define->m_parameters.end();

        for (; it_arg_type != it_arg_type_end && it_fn_param != it_fn_param_end;
            ++it_arg_type, ++it_fn_param)
        {
            if (!it_arg_type->has_value())
                continue;

            template_arguments_deduction_extraction_with_type(
                lex,
                (*it_fn_param)->m_type.value(),
                (*it_arg_type).value(),
                pending_template_params,
                out_determined_template_arg_pair);
        }
    }

    namespace
    {
        string _joined_deduction_position(
            const string& where_prefix,
            const string& leaf_at_root,
            const string& leaf_in_nested)
        {
            return where_prefix.empty()
                ? leaf_at_root
                : where_prefix + leaf_in_nested;
        }
    }

    string LangContext::get_type_holder_display_name(const AstTypeHolder* type_holder)
    {
        string result;

        if (type_holder->m_mutable_mark == AstTypeHolder::mutable_mark::MARK_AS_MUTABLE)
            result += u8"mut ";

        switch (type_holder->m_formal)
        {
        case AstTypeHolder::IDENTIFIER:
        {
            auto* identifier = type_holder->m_typeform.m_identifier;

            for (wo_pstring_t scope_name : identifier->m_scope)
            {
                result += *scope_name;
                result += "::";
            }
            result += *identifier->m_name;

            if (identifier->m_template_arguments.has_value())
            {
                result += "<";
                bool first_argument = true;
                for (AstTemplateArgument* argument : identifier->m_template_arguments.value())
                {
                    if (!first_argument)
                        result += ", ";
                    first_argument = false;

                    if (argument->is_type())
                        result += get_type_holder_display_name(argument->get_type());
                    else if (argument->get_constant()->node_type == AstBase::AST_VALUE_VARIABLE)
                        result += *static_cast<AstValueVariable*>(
                            argument->get_constant())->m_identifier->m_name;
                    else
                        result += u8"...";
                }
                result += ">";
            }
            break;
        }
        case AstTypeHolder::FUNCTION:
        {
            auto& function = type_holder->m_typeform.m_function;

            result += "(";
            bool first_parameter = true;
            for (AstTypeHolder* parameter : function.m_parameters)
            {
                if (!first_parameter)
                    result += ", ";
                first_parameter = false;

                result += get_type_holder_display_name(parameter);
            }
            if (function.m_is_variadic)
            {
                if (!first_parameter)
                    result += ", ";
                result += "...";
            }
            result += ")=> ";
            result += get_type_holder_display_name(function.m_return_type);
            break;
        }
        case AstTypeHolder::TUPLE:
        {
            auto& tuple = type_holder->m_typeform.m_tuple;

            result += "(";
            bool first_element = true;
            for (AstTypeHolder* element : tuple.m_fields)
            {
                if (!first_element)
                    result += ", ";
                first_element = false;

                result += get_type_holder_display_name(element);
            }
            result += ")";
            break;
        }
        case AstTypeHolder::STRUCTURE:
        {
            auto& structure = type_holder->m_typeform.m_structure;

            result += u8"struct{";
            bool first_field = true;
            for (AstStructFieldDefine* field : structure.m_fields)
            {
                if (!first_field)
                    result += ", ";
                first_field = false;

                result += *field->m_name;
                result += ": ";
                result += get_type_holder_display_name(field->m_type);
            }
            result += "}";
            break;
        }
        case AstTypeHolder::UNION:
        {
            auto& union_type = type_holder->m_typeform.m_union;

            result += u8"union{";
            bool first_field = true;
            for (auto& field : union_type.m_fields)
            {
                if (!first_field)
                    result += ", ";
                first_field = false;

                result += *field.m_label;
                if (field.m_item.has_value())
                {
                    result += "(";
                    result += get_type_holder_display_name(field.m_item.value());
                    result += ")";
                }
            }
            result += "}";
            break;
        }
        case AstTypeHolder::UNDERLYING:
            result += u8"raw(";
            result += get_type_holder_display_name(type_holder->m_typeform.m_baseof);
            result += ")";
            break;
        case AstTypeHolder::TYPEOF:
            result += u8"typeof(...)";
            break;
        default:
            result = u8"?";
            break;
        }

        return result;
    }

    optional<LangContext::TemplateDeductionMismatchReason>
    LangContext::explain_type_mismatch_blocking_template_deduction(
        const AstTypeHolder* accept_type_formal,
        lang_TypeInstance* applying_type_instance,
        const vector<AstTemplateParam*>& pending_template_params,
        const string& where_prefix)
    {
        // Positions that do not involve any pending template parameter
        // cannot block deduction; their mismatches are reported by the
        // regular type checking.
        if (!check_type_may_dependence_template_parameters(
            accept_type_formal, pending_template_params))
            return nullopt;

        auto make_reason = [&where_prefix, this, accept_type_formal, applying_type_instance]()
        {
            string position = where_prefix.empty()
                ? string(WO_MSG_TEMPLATE_DEDUCT_POSITION_TYPE)
                : where_prefix;

            return TemplateDeductionMismatchReason
            {
                position,
                get_type_holder_display_name(accept_type_formal),
                get_type_name(applying_type_instance),
            };
        };

        switch (accept_type_formal->m_formal)
        {
        case AstTypeHolder::IDENTIFIER:
        {
            auto* identifier = accept_type_formal->m_typeform.m_identifier;

            switch (identifier->m_formal)
            {
            case AstIdentifier::identifier_formal::FROM_TYPE:
                // Cannot be explained.
                return nullopt;
            case AstIdentifier::identifier_formal::FROM_CURRENT:
                if (identifier->m_scope.empty())
                {
                    auto fnd = find_if(
                        pending_template_params.begin(),
                        pending_template_params.end(),
                        [identifier](AstTemplateParam* p)
                        {
                            return p->m_param_name == identifier->m_name
                                && !p->m_marked_type.has_value() /* Is not constant */;
                        });

                    if (fnd != pending_template_params.end())
                    {
                        // The deduction position. `mut T` cannot match an
                        // immutable actual type, which also blocks deduction.
                        if (accept_type_formal->m_mutable_mark == AstTypeHolder::mutable_mark::MARK_AS_MUTABLE
                            && !applying_type_instance->is_mutable())
                            break;

                        return nullopt;
                    }
                }
                /* FALL THROUGH */
                [[fallthrough]];
            case AstIdentifier::identifier_formal::FROM_GLOBAL:
            {
                // Reuse the symbol resolved during the deduction pass, do
                // not resolve it again here (resolution may record errors).
                if (!identifier->m_LANG_determined_symbol.has_value())
                    return nullopt;

                lang_Symbol* determined_type_symbol = identifier->m_LANG_determined_symbol.value();
                switch (determined_type_symbol->m_symbol_kind)
                {
                case lang_Symbol::kind::TYPE:
                    break;
                case lang_Symbol::kind::TYPE_ALIAS:
                {
                    if (determined_type_symbol->m_is_template)
                        return nullopt;

                    if (!determined_type_symbol->m_type_alias_instance->m_determined_type.has_value())
                        return nullopt;

                    determined_type_symbol = determined_type_symbol
                        ->m_type_alias_instance->m_determined_type.value()->m_symbol;
                    break;
                }
                default:
                    // Not a type symbol, cannot explain.
                    return nullopt;
                }

                if (determined_type_symbol != applying_type_instance->m_symbol)
                    // Not match!
                    return make_reason();

                if (identifier->m_template_arguments.has_value()
                    && !applying_type_instance->m_instance_template_arguments.has_value())
                    // e.g. formal `array<T>` but a template-less instance.
                    return make_reason();

                break;
            }
            default:
                return nullopt;
            }

            // Walk through template arguments, e.g. `array<T>` vs `array<bool>`.
            if (identifier->m_template_arguments.has_value()
                && applying_type_instance->m_instance_template_arguments.has_value())
            {
                auto& identifier_template_arguments =
                    identifier->m_template_arguments.value();
                auto& instance_template_arguments =
                    applying_type_instance->m_instance_template_arguments.value();

                for (size_t argument_index = 0;
                    argument_index < identifier_template_arguments.size()
                    && argument_index < instance_template_arguments.size();
                    ++argument_index)
                {
                    const AstTemplateArgument* formal_argument =
                        identifier_template_arguments[argument_index];
                    if (!formal_argument->is_type())
                        continue;

                    string nested_where = _joined_deduction_position(
                        where_prefix,
                        WO_MSG_TEMPLATE_DEDUCT_TEMPLATE_ARGUMENT_NO(argument_index + 1),
                        WO_MSG_TEMPLATE_DEDUCT_TEMPLATE_ARGUMENT_NO_NESTED(argument_index + 1));

                    if (auto reason = explain_type_mismatch_blocking_template_deduction(
                        formal_argument->get_type(),
                        instance_template_arguments[argument_index].m_type,
                        pending_template_params,
                        nested_where))
                        return reason;
                }
            }

            return nullopt;
        }
        case AstTypeHolder::TYPEOF:
        case AstTypeHolder::UNDERLYING:
            // Cannot be explained.
            return nullopt;
        case AstTypeHolder::FUNCTION:
        {
            if (applying_type_instance->m_symbol != m_origin_types.m_function)
                // Not a function type.
                return make_reason();

            auto instance_type_determined_base_may_null = applying_type_instance->get_determined_type();
            if (!instance_type_determined_base_may_null.has_value())
                // Not determined yet.
                return nullopt;

            auto* instance_type_determined_base = instance_type_determined_base_may_null.value();
            if (instance_type_determined_base->m_base_type != lang_TypeInstance::DeterminedType::FUNCTION)
                // Not function.
                return make_reason();

            auto& function = accept_type_formal->m_typeform.m_function;
            auto* instance_type_determined_base_fn =
                instance_type_determined_base->m_external_type_description.m_function;

            if (function.m_is_variadic != instance_type_determined_base_fn->m_is_variadic
                || function.m_parameters.size() != instance_type_determined_base_fn->m_param_types.size())
                // Function signature not match.
                return make_reason();

            for (size_t parameter_index = 0;
                parameter_index < function.m_parameters.size();
                ++parameter_index)
            {
                string nested_where = _joined_deduction_position(
                    where_prefix,
                    WO_MSG_TEMPLATE_DEDUCT_PARAMETER_NO(parameter_index + 1),
                    WO_MSG_TEMPLATE_DEDUCT_PARAMETER_NO_NESTED(parameter_index + 1));

                if (auto reason = explain_type_mismatch_blocking_template_deduction(
                    function.m_parameters[parameter_index],
                    instance_type_determined_base_fn->m_param_types[parameter_index],
                    pending_template_params,
                    nested_where))
                    return reason;
            }

            return explain_type_mismatch_blocking_template_deduction(
                function.m_return_type,
                instance_type_determined_base_fn->m_return_type,
                pending_template_params,
                _joined_deduction_position(
                    where_prefix,
                    WO_MSG_TEMPLATE_DEDUCT_RETURN_TYPE,
                    WO_MSG_TEMPLATE_DEDUCT_RETURN_TYPE_NESTED));
        }
        case AstTypeHolder::STRUCTURE:
        {
            if (applying_type_instance->m_symbol != m_origin_types.m_struct)
                // User define type.
                return make_reason();

            auto instance_type_determined_base_may_null = applying_type_instance->get_determined_type();
            if (!instance_type_determined_base_may_null.has_value())
                return nullopt;

            auto* instance_type_determined_base = instance_type_determined_base_may_null.value();
            if (instance_type_determined_base->m_base_type != lang_TypeInstance::DeterminedType::STRUCT)
                return make_reason();

            auto& structure = accept_type_formal->m_typeform.m_structure;
            auto* instance_type_determined_base_struct =
                instance_type_determined_base->m_external_type_description.m_struct;

            if (structure.m_fields.size() != instance_type_determined_base_struct->m_member_types.size())
                // Field count not match.
                return make_reason();

            int64_t member_index = 0;
            for (AstStructFieldDefine* field : structure.m_fields)
            {
                auto fnd = instance_type_determined_base_struct->m_member_types.find(field->m_name);
                if (fnd == instance_type_determined_base_struct->m_member_types.end()
                    || member_index != fnd->second.m_offset)
                    // Field layout not match.
                    return make_reason();

                string nested_where = _joined_deduction_position(
                    where_prefix,
                    WO_MSG_TEMPLATE_DEDUCT_FIELD_NAME(*field->m_name),
                    WO_MSG_TEMPLATE_DEDUCT_FIELD_NAME_NESTED(*field->m_name));

                if (auto reason = explain_type_mismatch_blocking_template_deduction(
                    field->m_type,
                    fnd->second.m_member_type,
                    pending_template_params,
                    nested_where))
                    return reason;

                ++member_index;
            }

            return nullopt;
        }
        case AstTypeHolder::TUPLE:
        {
            if (applying_type_instance->m_symbol != m_origin_types.m_tuple)
                // User define type.
                return make_reason();

            auto instance_type_determined_base_may_null = applying_type_instance->get_determined_type();
            if (!instance_type_determined_base_may_null.has_value())
                return nullopt;

            auto* instance_type_determined_base = instance_type_determined_base_may_null.value();
            if (instance_type_determined_base->m_base_type != lang_TypeInstance::DeterminedType::TUPLE)
                return make_reason();

            auto& tuple = accept_type_formal->m_typeform.m_tuple;
            auto* instance_type_determined_base_tuple =
                instance_type_determined_base->m_external_type_description.m_tuple;

            if (tuple.m_fields.size() != instance_type_determined_base_tuple->m_element_types.size())
                // Element count not match.
                return make_reason();

            for (size_t element_index = 0; element_index < tuple.m_fields.size(); ++element_index)
            {
                string nested_where = _joined_deduction_position(
                    where_prefix,
                    WO_MSG_TEMPLATE_DEDUCT_ELEMENT_NO(element_index + 1),
                    WO_MSG_TEMPLATE_DEDUCT_ELEMENT_NO_NESTED(element_index + 1));

                if (auto reason = explain_type_mismatch_blocking_template_deduction(
                    tuple.m_fields[element_index],
                    instance_type_determined_base_tuple->m_element_types[element_index],
                    pending_template_params,
                    nested_where))
                    return reason;
            }

            return nullopt;
        }
        case AstTypeHolder::UNION:
        default:
            return nullopt;
        }
    }

    void LangContext::report_template_deduction_failure_details(
        lexer& lex,
        AstBase* fallback_node,
        const vector<AstTemplateParam*>& pending_template_params,
        const vector<TemplateDeductionSite>& deduction_sites)
    {
        for (AstTemplateParam* pending_param : pending_template_params)
        {
            const vector<AstTemplateParam*> only_this_pending{ pending_param };

            optional<const TemplateDeductionSite*> matched_site;
            bool appear_in_any_site = false;
            for (const TemplateDeductionSite& site : deduction_sites)
            {
                if (!check_type_may_dependence_template_parameters(
                        site.m_formal_type, only_this_pending))
                    continue;

                appear_in_any_site = true;

                if (!matched_site.has_value()
                    && site.m_argument.has_value()
                    && site.m_argument.value()->m_LANG_determined_type.has_value())
                    // The first site whose argument type is known, use it to
                    // explain the failure.
                    matched_site = &site;
            }

            if (!appear_in_any_site)
            {
                lex.record_lang_error(lexer::msglevel_t::infom, fallback_node,
                    diagnose::lang1::info_template_deduct_no_deduction_site{(*pending_param->m_param_name).c_str()});
                continue;
            }

            if (!matched_site.has_value())
                // No argument with a determined type to compare against.
                continue;

            const TemplateDeductionSite* site = matched_site.value();
            AstValueBase* argument = site->m_argument.value();
            lang_TypeInstance* actual_type = argument->m_LANG_determined_type.value();

            lex.record_lang_error(lexer::msglevel_t::infom, argument,
                diagnose::lang2::info_template_deduct_mismatch_between_param_and_arg{site->m_site_label.c_str(), get_type_holder_display_name(site->m_formal_type).c_str(), actual_type});

            if (auto reason = explain_type_mismatch_blocking_template_deduction(
                site->m_formal_type,
                actual_type,
                pending_template_params,
                string()))
            {
                lex.record_lang_error(lexer::msglevel_t::infom, argument,
                    diagnose::lang1::info_template_deduct_mismatch_at_position{reason->m_position.c_str(), reason->m_expected.c_str(), reason->m_actual.c_str(), (*pending_param->m_param_name).c_str()});
            }
        }
    }

    AstValueBase* LangContext::get_marked_origin_value_node(AstValueBase* node)
    {
        for (;;)
        {
            switch (node->node_type)
            {
            case AstBase::AST_VALUE_MARK_AS_IMMUTABLE:
            {
                node = static_cast<AstValueMarkAsImmutable*>(node)->m_marked_value;
                continue;
            }
            case AstBase::AST_VALUE_MARK_AS_MUTABLE:
            {
                node = static_cast<AstValueMarkAsMutable*>(node)->m_marked_value;
                continue;
            }
            default:
                break;
            }
            break;
        }
        return node;
    }
    //////////////////////////////////////

    lang_TemplateReference lang_TemplateReference::describe(AstIdentifier* identifier)
    {
        wo_assert(identifier->m_LANG_determined_symbol.has_value());

        lang_TemplateReference reference;
        reference.m_identifier = identifier;
        reference.m_symbol = identifier->m_LANG_determined_symbol.value();
        reference.m_template_params = &reference.m_symbol->template_params();

        if (identifier->m_template_arguments.has_value())
        {
            reference.m_written_arguments.reserve(
                identifier->m_template_arguments.value().size());

            for (auto* written_argument : identifier->m_template_arguments.value())
            {
                if (written_argument->is_type())
                    reference.m_written_arguments.emplace_back(
                        written_argument->get_type()->m_LANG_determined_type.value());
                else
                    reference.m_written_arguments.emplace_back(written_argument->get_constant());
            }
        }

        return reference;
    }
    vector<AstTemplateParam*> lang_TemplateReference::pending_params() const
    {
        const size_t covered = min(m_written_arguments.size(), m_template_params->size());
        return vector<AstTemplateParam*>(m_template_params->begin() + covered, m_template_params->end());
    }
    vector<AstIdentifier::TemplateArgumentInstance> lang_TemplateReference::given_arguments() const
    {
        vector<AstIdentifier::TemplateArgumentInstance> arguments = m_written_arguments;

        if (m_identifier->m_LANG_determined_and_appended_template_arguments.has_value())
        {
            const auto& deduced_arguments =
                m_identifier->m_LANG_determined_and_appended_template_arguments.value();
            arguments.insert(arguments.end(), deduced_arguments.begin(), deduced_arguments.end());
        }

        return arguments;
    }
    vector<AstTemplateParam*> lang_TemplateReference::start_deduction(
        unordered_map<wo_pstring_t, AstIdentifier::TemplateArgumentInstance>* out_deduced) const
    {
        for (size_t position = 0;
            position < m_written_arguments.size() && position < m_template_params->size();
            ++position)
        {
            out_deduced->insert(
                make_pair((*m_template_params)[position]->m_param_name, m_written_arguments[position]));
        }

        return pending_params();
    }
    void lang_TemplateReference::append_deduced_arguments(
        const vector<AstIdentifier::TemplateArgumentInstance>& arguments) const
    {
        m_identifier->m_LANG_determined_and_appended_template_arguments = arguments;
    }

    vector<AstIdentifier::TemplateArgumentInstance> LangContext::collect_deduced_arguments(
        const vector<AstTemplateParam*>& params,
        const unordered_map<wo_pstring_t, AstIdentifier::TemplateArgumentInstance>& deduced,
        vector<AstTemplateParam*>* out_missing)
    {
        vector<AstIdentifier::TemplateArgumentInstance> arguments;
        arguments.reserve(params.size());

        for (auto* param : params)
        {
            auto fnd = deduced.find(param->m_param_name);
            if (fnd != deduced.end())
                arguments.push_back(fnd->second);
            else if (out_missing != nullptr)
                out_missing->push_back(param);
        }

        return arguments;
    }

    bool LangContext::check_template_arguments_presence(
        lexer& lex, const lang_TemplateReference& reference, bool allow_alias_refill)
    {
        lang_Symbol* symbol = reference.m_symbol;

        if (symbol->m_is_builtin)
            return true;

        const bool has_arguments =
            reference.m_identifier->m_template_arguments.has_value()
            || reference.m_identifier->m_LANG_determined_and_appended_template_arguments.has_value();

        if (has_arguments == symbol->m_is_template)
            return true;

        if (symbol->m_is_template)
        {
            lex.record_lang_error(lexer::msglevel_t::error, reference.m_identifier,
                diagnose::lang2::err_expected_template_argument{symbol});
        }
        else
        {
            // Arguments given to a non-template type alias instantiate the type
            // it names.
            if (allow_alias_refill && symbol->m_symbol_kind == lang_Symbol::kind::TYPE_ALIAS)
                return true;

            lex.record_lang_error(lexer::msglevel_t::error, reference.m_identifier,
                diagnose::lang2::err_unexpected_template_argument{symbol});
        }

        if (symbol->m_symbol_declare_ast.has_value())
        {
            lex.record_lang_error(lexer::msglevel_t::infom, symbol->m_symbol_declare_ast.value(),
                diagnose::lang1::info_symbol_named_defined_here{get_symbol_name(symbol)});
        }

        return false;
    }

    namespace
    {
        // True once `identifier` denotes the symbol its name resolves to. Until
        // then its processing is pushed: that may be more than a lookup (see
        // LangContext::prepare_value_template_deduction).
        bool identifier_resolved_or_pushed(
            AstIdentifier* identifier, LangContext::PassProcessStackT& out_stack)
        {
            if (identifier->finished_state == LangContext::pass_behavior::OKAY)
                return true;

            out_stack.push(identifier);
            return false;
        }
    }

    LangContext::template_deduction_need LangContext::prepare_value_template_deduction(
        AstValueBase* target, PassProcessStackT& out_stack)
    {
        target = get_marked_origin_value_node(target);

        // An anonymous function whose parameter types are template marks cannot
        // be evaluated before they are deduced from the type it is passed to.
        if (target->node_type == AstBase::AST_VALUE_FUNCTION)
        {
            return static_cast<AstValueFunction*>(target)->m_pending_param_type_mark_template.has_value()
                ? template_deduction_need::NEEDED
                : template_deduction_need::NONE;
        }

        if (target->node_type != AstBase::AST_VALUE_VARIABLE)
            return template_deduction_need::NONE;

        AstIdentifier* identifier = static_cast<AstValueVariable*>(target)->m_identifier;
        if (!identifier_resolved_or_pushed(identifier, out_stack))
            return template_deduction_need::PENDING;

        lang_Symbol* symbol = identifier->m_LANG_determined_symbol.value();

        // Only a function has its parameters deduced from what it is passed to;
        // anything else generic needs its arguments written.
        if (symbol->m_symbol_kind != lang_Symbol::kind::VARIABLE
            || !symbol->m_is_template
            || symbol->m_template_value_instances->m_mutable
            || symbol->m_template_value_instances->m_origin_value_ast->node_type != AstBase::AST_VALUE_FUNCTION)
            return template_deduction_need::NONE;

        return lang_TemplateReference::describe(identifier).pending_params().empty()
            ? template_deduction_need::NONE
            : template_deduction_need::NEEDED;
    }
    LangContext::template_deduction_need LangContext::prepare_struct_type_template_deduction(
        AstTypeHolder* target, PassProcessStackT& out_stack)
    {
        if (target->m_formal != AstTypeHolder::IDENTIFIER)
            return template_deduction_need::NONE;

        AstIdentifier* identifier = target->m_typeform.m_identifier;
        if (!identifier_resolved_or_pushed(identifier, out_stack))
            return template_deduction_need::PENDING;

        lang_Symbol* symbol = identifier->m_LANG_determined_symbol.value();

        // Only a struct type can be deduced from the values of its members.
        if (symbol->m_symbol_kind != lang_Symbol::kind::TYPE
            || !symbol->m_is_template
            || symbol->m_template_type_instances->m_origin_value_ast->node_type != AstBase::AST_TYPE_HOLDER
            || static_cast<AstTypeHolder*>(symbol->m_template_type_instances->m_origin_value_ast)->m_formal
                != AstTypeHolder::STRUCTURE)
            return template_deduction_need::NONE;

        return lang_TemplateReference::describe(identifier).pending_params().empty()
            ? template_deduction_need::NONE
            : template_deduction_need::NEEDED;
    }

#endif
}