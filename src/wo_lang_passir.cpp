#include "wo_afx.hpp"

// Lang-typed diagnose payloads (wo::diagnose::lang2): their render() needs
// the now-complete LangContext pulled in by wo_afx.hpp above.
#include "wo_lang_diagnose_lang.hpp"

namespace wo
{
    using namespace std;
#ifndef WO_DISABLE_COMPILER
    using namespace ast;
    void BytecodeGenerateContext::begin_loop_while(AstWhile* ast)
    {
        m_loop_content_stack.push_back(
            LoopContent{
                ast->m_LANG_binded_label.has_value()
                    ? optional(ast->m_LANG_binded_label.value()->m_label)
                    : nullopt,
                c().named_label(ast, "#while_end"),
                c().named_label(ast, "#while_begin")
            });
    }
    void BytecodeGenerateContext::begin_loop_for(AstFor* ast)
    {
        m_loop_content_stack.push_back(
            LoopContent{
                ast->m_LANG_binded_label.has_value()
                    ? optional(ast->m_LANG_binded_label.value()->m_label)
                    : nullopt,
                c().named_label(ast, "#for_end"),
                c().named_label(ast, "#for_next"),
            });
    }
    optional<BytecodeGenerateContext::LoopContent*>
        BytecodeGenerateContext::find_nearest_loop_content_label(
            const optional<wo_pstring_t>& label)
    {
        auto loop_rend = m_loop_content_stack.rend();
        for (auto it = m_loop_content_stack.rbegin();
            it != loop_rend;
            ++it)
        {
            if (!label.has_value()
                || (it->m_label.has_value() && it->m_label.value() == label.value()))
                return &(*it);
        }
        return nullopt;
    }

    void BytecodeGenerateContext::end_loop()
    {
        wo_assert(!m_loop_content_stack.empty());
        m_loop_content_stack.pop_back();
    }

    namespace
    {
        bool is_int_or_handle_type(lang_TypeInstance::DeterminedType::base_type bt)
        {
            return bt == lang_TypeInstance::DeterminedType::INTEGER
                || bt == lang_TypeInstance::DeterminedType::HANDLE;
        }

        optional<AstValueBinaryOperator*> try_get_optimizable_comparison_binop(AstValueBase* cond)
        {
            if (cond->node_type != AstBase::AST_VALUE_BINARY_OPERATOR)
                return nullopt;

            auto* binop = static_cast<AstValueBinaryOperator*>(cond);

            if (binop->m_LANG_overload_call.has_value())
                return nullopt;

            switch (binop->m_operator)
            {
            case AstValueBinaryOperator::LESS:
            case AstValueBinaryOperator::LESS_EQUAL:
            case AstValueBinaryOperator::GREATER:
            case AstValueBinaryOperator::GREATER_EQUAL:
            case AstValueBinaryOperator::EQUAL:
            case AstValueBinaryOperator::NOT_EQUAL:
                break;
            default:
                return nullopt;
            }

            auto* left_type_instance = binop->m_left->m_LANG_determined_type.value();
            auto* right_type_instance = binop->m_right->m_LANG_determined_type.value();

            if (!is_int_or_handle_type(left_type_instance->get_determined_type().value()->m_base_type)
                || !is_int_or_handle_type(right_type_instance->get_determined_type().value()->m_base_type))
                return nullopt;

            return binop;
        }

        // The predicate of a comparison operator.
        woort_IRv2Predicate comparison_predicate(ast::AstValueBinaryOperator::operator_type op)
        {
            switch (op)
            {
            case ast::AstValueBinaryOperator::LESS:          return WOORT_IRv2_PRED_LT;
            case ast::AstValueBinaryOperator::LESS_EQUAL:    return WOORT_IRv2_PRED_LE;
            case ast::AstValueBinaryOperator::GREATER:       return WOORT_IRv2_PRED_GT;
            case ast::AstValueBinaryOperator::GREATER_EQUAL: return WOORT_IRv2_PRED_GE;
            case ast::AstValueBinaryOperator::EQUAL:         return WOORT_IRv2_PRED_EQ;
            case ast::AstValueBinaryOperator::NOT_EQUAL:     return WOORT_IRv2_PRED_NE;
            default:
                wo_error("Unknown comparison operator.");
                return WOORT_IRv2_PRED_EQ;
            }
        }

        // The predicate that holds when the comparison does not.
        woort_IRv2Predicate negated_predicate(woort_IRv2Predicate predicate)
        {
            switch (predicate)
            {
            case WOORT_IRv2_PRED_LT: return WOORT_IRv2_PRED_GE;
            case WOORT_IRv2_PRED_LE: return WOORT_IRv2_PRED_GT;
            case WOORT_IRv2_PRED_GT: return WOORT_IRv2_PRED_LE;
            case WOORT_IRv2_PRED_GE: return WOORT_IRv2_PRED_LT;
            case WOORT_IRv2_PRED_EQ: return WOORT_IRv2_PRED_NE;
            default:                 return WOORT_IRv2_PRED_EQ;
            }
        }

        void emit_optimized_jcc_negated(
            IRCompiler& c,
            AstValueBinaryOperator* binop,
            const woort_IRv2Value* left,
            const woort_IRv2Value* right,
            IRLabel* target)
        {
            c.jcc_cmp(negated_predicate(comparison_predicate(binop->m_operator)), left, right, target);
        }

        void emit_optimized_jcc_direct(
            IRCompiler& c,
            AstValueBinaryOperator* binop,
            const woort_IRv2Value* left,
            const woort_IRv2Value* right,
            IRLabel* target)
        {
            c.jcc_cmp(comparison_predicate(binop->m_operator), left, right, target);
        }
    }

    bool LangContext::update_instance_storage_and_code_gen_passir(
        lang_ValueInstance* instance,
        const woort_IRv2Value* to_store,
        const optional<uint32_t>& member_offset)
    {
        IRCompiler& c = m_ircontext.c();
        lang_TypeInstance* const type = instance->m_determined_type.value();
        const woort_IRv2Type ir_type = convert_lang_type_to_irv2_slot(type);

        const woort_IRv2Value* value = to_store;
        if (member_offset.has_value())
        {
            // The variable is one field of the struct.
            value = c.index_struct(to_store, member_offset.value(), ir_type);
        }

        if (instance->m_symbol->m_is_global
            || instance->m_symbol->is_declared_as_static())
        {
            // Is static variable,
            const bool use_pvalue = m_repl_context.has_value()
                && m_repl_context.value()->m_pvalue_indirect_for_mutable_statics
                && instance->m_mutable;

            woort_IRv2Global* const slot = c.global(
                use_pvalue ? WOORT_IRv2_TYPE_PVALUE : ir_type,
                instance->m_symbol->m_name->c_str());

            instance->m_IR_storage.emplace(
                lang_ValueInstance::Storage(c.global_index(slot), use_pvalue));

            if (use_pvalue)
                c.store(slot, c.mk_pvalue(value));
            else
                c.store(slot, c.convert(value, ir_type));
        }
        else
        {
            // Is stack variable.
            woort_IRv2Variable* const variable =
                c.variable(ir_type, instance->m_symbol->m_name->c_str());

            instance->m_IR_storage.emplace(
                lang_ValueInstance::Storage(variable));

            c.store_var(variable, c.convert(value, ir_type));
        }
        return true;
    }

    bool LangContext::update_pattern_storage_and_code_gen_passir(
        lexer& lex,
        AstPatternBase* pattern,
        const woort_IRv2Value* to_store,
        const optional<uint32_t>& member_offset)
    {
        switch (pattern->node_type)
        {
        case AstBase::AST_PATTERN_SINGLE:
        {
            AstPatternSingle* pattern_single = static_cast<AstPatternSingle*>(pattern);
            lang_Symbol* pattern_symbol = pattern_single->m_LANG_declared_symbol.value();

            wo_assert(!pattern_symbol->m_is_template
                && pattern_symbol->m_symbol_kind == lang_Symbol::kind::VARIABLE);

            lang_ValueInstance* pattern_value_instance = pattern_symbol->m_value_instance;
            if (!pattern_value_instance->IR_need_storage())
                // Skip, constant.
                return true;

            return update_instance_storage_and_code_gen_passir(
                pattern_value_instance, to_store, member_offset);
        }
        case AstBase::AST_PATTERN_TUPLE:
        {
            AstPatternTuple* pattern_tuple = static_cast<AstPatternTuple*>(pattern);

            const woort_IRv2Value* tuple_source;
            if (member_offset.has_value())
            {
                // The nested tuple is one field of the outer one.
                tuple_source = m_ircontext.c().index_struct(
                    to_store,
                    member_offset.value(),
                    WOORT_IRv2_TYPE_STRUCT);
            }
            else
                tuple_source = to_store;

            bool match_pattern_result = true;
            uint32_t struct_offset = 0;
            for (auto* sub_pattern : pattern_tuple->m_fields)
            {
                if (!update_pattern_storage_and_code_gen_passir(
                    lex, sub_pattern, tuple_source, struct_offset))
                {
                    match_pattern_result = false;
                    break;
                }

                struct_offset++;
            }
            return match_pattern_result;
        }
        case AstBase::AST_PATTERN_STRUCT:
        {
            AstPatternStruct* pattern_struct = static_cast<AstPatternStruct*>(pattern);

            const woort_IRv2Value* struct_source;
            if (member_offset.has_value())
            {
                // The nested struct is one field of the outer one.
                struct_source = m_ircontext.c().index_struct(
                    to_store,
                    member_offset.value(),
                    WOORT_IRv2_TYPE_STRUCT);
            }
            else
                struct_source = to_store;

            // A member's place is its offset, set in pass1. One that binds
            // nothing is not even read.
            bool match_pattern_result = true;
            for (auto* field : pattern_struct->m_fields)
            {
                wo_assert(field->m_LANG_offset.has_value());

                if (!update_pattern_storage_and_code_gen_passir(
                    lex, field->m_pattern, struct_source, (uint32_t)field->m_LANG_offset.value()))
                {
                    match_pattern_result = false;
                    break;
                }
            }
            return match_pattern_result;
        }
        case AstBase::AST_PATTERN_TAKEPLACE:
        {
            // Nothing todo.
            return true;
        }
        default:
            wo_error("Unknown pattern type.");
            return false;
        }
    }

    void LangContext::init_passir()
    {
        // No need to impl:
        // WO_LANG_REGISTER_PROCESSER(AstIdentifier, AstBase::AST_IDENTIFIER, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstTemplateArgument, AstBase::AST_TEMPLATE_ARGUMENT, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstTemplateParam, AstBase::AST_TEMPLATE_PARAM, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstStructFieldDefine, AstBase::AST_STRUCT_FIELD_DEFINE, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstTypeHolder, AstBase::AST_TYPE_HOLDER, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstWhereConstraints, AstBase::AST_WHERE_CONSTRAINTS, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstValueFunctionCall_FakeAstArgumentDeductionContextA,
        //    AstBase::AST_VALUE_FUNCTION_CALL_FAKE_AST_ARGUMENT_DEDUCTION_CONTEXT_A, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstValueFunctionCall_FakeAstArgumentDeductionContextB,
        //    AstBase::AST_VALUE_FUNCTION_CALL_FAKE_AST_ARGUMENT_DEDUCTION_CONTEXT_B, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstPatternVariable, AstBase::AST_PATTERN_VARIABLE, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstPatternIndex, AstBase::AST_PATTERN_INDEX, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstFunctionParameterDeclare, AstBase::AST_FUNCTION_PARAMETER_DECLARE, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstKeyValuePair, AstBase::AST_KEY_VALUE_PAIR, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstStructFieldValuePair, AstBase::AST_STRUCT_FIELD_VALUE_PAIR, passir_A);
        // WO_LANG_REGISTER_PROCESSER(AstExternInformation, AstBase::AST_EXTERN_INFORMATION, passir_A);

        WO_LANG_REGISTER_PROCESSER(AstList, AstBase::AST_LIST, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstDefer, AstBase::AST_DEFER, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstVariableDefineItem, AstBase::AST_VARIABLE_DEFINE_ITEM, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstVariableDefines, AstBase::AST_VARIABLE_DEFINES, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstNamespace, AstBase::AST_NAMESPACE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstScope, AstBase::AST_SCOPE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstMatchCase, AstBase::AST_MATCH_CASE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstMatch, AstBase::AST_MATCH, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstIf, AstBase::AST_IF, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstWhile, AstBase::AST_WHILE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstFor, AstBase::AST_FOR, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstForeach, AstBase::AST_FOREACH, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstBreak, AstBase::AST_BREAK, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstContinue, AstBase::AST_CONTINUE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstReturn, AstBase::AST_RETURN, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstLabeled, AstBase::AST_LABELED, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstTypeDeclare, AstBase::AST_TYPE_DECLARE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstAliasTypeDeclare, AstBase::AST_ALIAS_TYPE_DECLARE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstAliasValueDeclare, AstBase::AST_ALIAS_VALUE_DECLARE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstUsingNamespace, AstBase::AST_USING_NAMESPACE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstEnumDeclare, AstBase::AST_ENUM_DECLARE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstUnionDeclare, AstBase::AST_UNION_DECLARE, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstNop, AstBase::AST_NOP, passir_A);
        WO_LANG_REGISTER_PROCESSER(AstEchoForREPL, AstBase::AST_ECHO_FOR_REPL, passir_A);

        // WO_LANG_REGISTER_PROCESSER(AstValueNothing, AstBase::AST_VALUE_NOTHING, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueMarkAsMutable, AstBase::AST_VALUE_MARK_AS_MUTABLE, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueMarkAsImmutable, AstBase::AST_VALUE_MARK_AS_IMMUTABLE, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueLiteral, AstBase::AST_VALUE_LITERAL, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueTypeid, AstBase::AST_VALUE_TYPEID, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueTypeCast, AstBase::AST_VALUE_TYPE_CAST, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueDoAsVoid, AstBase::AST_VALUE_DO_AS_VOID, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueTypeCheckIs, AstBase::AST_VALUE_TYPE_CHECK_IS, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueTypeCheckAssert, AstBase::AST_VALUE_TYPE_CHECK_ASSERT, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueVariable, AstBase::AST_VALUE_VARIABLE, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueFunctionCall, AstBase::AST_VALUE_FUNCTION_CALL, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueBinaryOperator, AstBase::AST_VALUE_BINARY_OPERATOR, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueUnaryOperator, AstBase::AST_VALUE_UNARY_OPERATOR, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueTribleOperator, AstBase::AST_VALUE_TRIBLE_OPERATOR, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstFakeValueUnpack, AstBase::AST_FAKE_VALUE_UNPACK, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueVariadicArgumentsPack, AstBase::AST_VALUE_VARIADIC_ARGUMENTS_PACK, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueIndex, AstBase::AST_VALUE_INDEX, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueFunction, AstBase::AST_VALUE_FUNCTION, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueArrayOrVec, AstBase::AST_VALUE_ARRAY_OR_VEC, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueDictOrMap, AstBase::AST_VALUE_DICT_OR_MAP, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueTuple, AstBase::AST_VALUE_TUPLE, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueStruct, AstBase::AST_VALUE_STRUCT, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueAssign, AstBase::AST_VALUE_ASSIGN, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueMakeUnion, AstBase::AST_VALUE_MAKE_UNION, passir_B);
        WO_LANG_REGISTER_PROCESSER(AstValueIROpnum, AstBase::AST_VALUE_IR_OPNUM, passir_B);
    }

#define WO_PASS_PROCESSER(AST) WO_PASS_PROCESSER_IMPL(AST, passir_A)
    WO_PASS_PROCESSER(AstList)
    {
        if (state == UNPROCESSED)
        {
            WO_CONTINUE_PROCESS_LIST(node->m_list);
            return HOLD;
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstDefer)
    {
        // NOTE: Donot generate code for AstDefer,
        // code will be generated in AstReturn & AstScope.

        return OKAY;
    }
    WO_PASS_PROCESSER(AstScope)
    {
        if (state == UNPROCESSED)
        {
            node->m_LANG_hold_state = AstScope::IR_HOLD_FOR_BODY_EVAL;
            WO_CONTINUE_PROCESS(node->m_body);
            return HOLD;
        }
        else if (state == HOLD)
        {
            switch (node->m_LANG_hold_state)
            {
            case AstScope::IR_HOLD_FOR_BODY_EVAL:
                if (!node->m_LANG_defer_instances.empty())
                {
                    node->m_LANG_hold_state = AstScope::IR_HOLD_FOR_DEFER_EVAL;
                    WO_CONTINUE_PROCESS_LIST(node->m_LANG_defer_instances);
                    return HOLD;
                }
                /* FALL-THROUGH */
                [[fallthrough]];
            case AstScope::IR_HOLD_FOR_DEFER_EVAL:
                break;
            default:
                break;
            }
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstNamespace)
    {
        if (state == UNPROCESSED)
        {
            WO_CONTINUE_PROCESS(node->m_body);
            return HOLD;
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstTypeDeclare)
    {
        wo_assert(state == UNPROCESSED);
        return OKAY;
    }
    WO_PASS_PROCESSER(AstAliasTypeDeclare)
    {
        wo_assert(state == UNPROCESSED);
        return OKAY;
    }
    WO_PASS_PROCESSER(AstAliasValueDeclare)
    {
        wo_assert(state == UNPROCESSED);
        return OKAY;
    }
    WO_PASS_PROCESSER(AstUsingNamespace)
    {
        wo_assert(state == UNPROCESSED);
        return OKAY;
    }
    WO_PASS_PROCESSER(AstEnumDeclare)
    {
        if (state == UNPROCESSED)
        {
            WO_CONTINUE_PROCESS(node->m_enum_body);
            WO_CONTINUE_PROCESS(node->m_enum_type_declare);
            return HOLD;
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstUnionDeclare)
    {
        if (state == UNPROCESSED)
        {
            if (node->m_union_namespace.has_value())
                WO_CONTINUE_PROCESS(node->m_union_namespace.value());

            WO_CONTINUE_PROCESS(node->m_union_type_declare);
            return HOLD;
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstIf)
    {
        if (state == UNPROCESSED)
        {
            if (node->m_condition->m_evaled_const_value.has_value())
            {
                if (node->m_condition->m_evaled_const_value.value().value_bool() != 0)
                    WO_CONTINUE_PROCESS(node->m_true_body);
                else if (node->m_false_body.has_value())
                    WO_CONTINUE_PROCESS(node->m_false_body.value());

                node->m_LANG_hold_state = AstIf::IR_HOLD_FOR_FALSE_BODY;
            }
            else
            {
                auto binop_may_null = try_get_optimizable_comparison_binop(node->m_condition);
                if (binop_may_null.has_value())
                {
                    auto* binop = binop_may_null.value();
                    m_ircontext.begin_eval_readonly(binop->m_left->m_LANG_determined_type.value());
                    if (!pass_final_value(lex, binop->m_left))
                        return FAILED;
                    auto* left_val = m_ircontext.take_eval_result();

                    m_ircontext.begin_eval_readonly(binop->m_right->m_LANG_determined_type.value());
                    if (!pass_final_value(lex, binop->m_right))
                        return FAILED;
                    auto* right_val = m_ircontext.take_eval_result();

                    emit_optimized_jcc_negated(m_ircontext.c(), binop, left_val, right_val,
                        m_ircontext.c().named_label(node, "#if_else"));
                }
                else
                {
                    m_ircontext.begin_eval_readonly(m_origin_types.m_bool.m_type_instance);
                    if (!pass_final_value(lex, node->m_condition))
                        return FAILED;

                    m_ircontext.c().jccz(
                        m_ircontext.take_eval_result(),
                        m_ircontext.c().named_label(node, "#if_else"));
                }

                WO_CONTINUE_PROCESS(node->m_true_body);

                node->m_LANG_hold_state = AstIf::IR_HOLD_FOR_TRUE_BODY;
            }
            return HOLD;
        }
        else if (state == HOLD)
        {
            switch (node->m_LANG_hold_state)
            {
            case AstIf::IR_HOLD_FOR_TRUE_BODY:
                if (node->m_false_body.has_value())
                {
                    m_ircontext.c().jmp(m_ircontext.c().named_label(node, "#if_end"));
                    WO_CONTINUE_PROCESS(node->m_false_body.value());
                }
                m_ircontext.c().bind(m_ircontext.c().named_label(node, "#if_else"));
                node->m_LANG_hold_state = AstIf::IR_HOLD_FOR_FALSE_BODY;

                return HOLD;
            case AstIf::IR_HOLD_FOR_FALSE_BODY:
                if (!node->m_condition->m_evaled_const_value.has_value()
                    && node->m_false_body.has_value())
                {
                    m_ircontext.c().bind(m_ircontext.c().named_label(node, "#if_end"));
                }
                break;
            default:
                wo_error("Unknown hold state.");
                break;
            }
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstWhile)
    {
        if (state == UNPROCESSED)
        {
            bool dead_loop = false;
            if (node->m_condition->m_evaled_const_value.has_value())
            {
                if (node->m_condition->m_evaled_const_value.value().value_bool() == 0)
                    return OKAY; // Skip body.

                dead_loop = true;
            }
            m_ircontext.c().bind(m_ircontext.c().named_label(node, "#while_begin"));

            if (!dead_loop)
            {
                auto binop_may_null = try_get_optimizable_comparison_binop(node->m_condition);
                if (binop_may_null.has_value())
                {
                    auto* binop = binop_may_null.value();
                    m_ircontext.begin_eval_readonly(binop->m_left->m_LANG_determined_type.value());
                    if (!pass_final_value(lex, binop->m_left))
                        return FAILED;
                    auto* left_val = m_ircontext.take_eval_result();

                    m_ircontext.begin_eval_readonly(binop->m_right->m_LANG_determined_type.value());
                    if (!pass_final_value(lex, binop->m_right))
                        return FAILED;
                    auto* right_val = m_ircontext.take_eval_result();

                    emit_optimized_jcc_negated(m_ircontext.c(), binop, left_val, right_val,
                        m_ircontext.c().named_label(node, "#while_end"));
                }
                else
                {
                    m_ircontext.begin_eval_readonly(m_origin_types.m_bool.m_type_instance);
                    if (!pass_final_value(lex, node->m_condition))
                        return FAILED;

                    m_ircontext.c().jccz(
                        m_ircontext.take_eval_result(),
                        m_ircontext.c().named_label(node, "#while_end"));
                }
            }

            // Loop begin
            m_ircontext.begin_loop_while(node);

            WO_CONTINUE_PROCESS(node->m_body);

            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.c().jmp(m_ircontext.c().named_label(node, "#while_begin"));
            m_ircontext.c().bind(m_ircontext.c().named_label(node, "#while_end"));

            m_ircontext.end_loop();
        }
        else
        {
            // Failed, we still need to end the loop.
            m_ircontext.end_loop();
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstFor)
    {
        /*
        for (INITEXPR; COND; NEXT)
            BODY
        ===========================>
            ..InitExpr..
            jfwd _for_cond
        _for_begin:
            ..Body..
        _for_next:
            NEXT
        _for_cond:
            jCOND _for_begin
        for_end:
        */

        if (state == UNPROCESSED)
        {
            if (node->m_initial.has_value())
                WO_CONTINUE_PROCESS(node->m_initial.value());

            node->m_LANG_hold_state = AstFor::IR_HOLD_FOR_INIT_EVAL;
            return HOLD;
        }
        else if (state == HOLD)
        {
            switch (node->m_LANG_hold_state)
            {
            case AstFor::IR_HOLD_FOR_INIT_EVAL:
                if (node->m_condition.has_value()
                    && !node->m_condition.value()->m_evaled_const_value.has_value())
                {
                    // Need runtime cond.
                    m_ircontext.c().jmp(m_ircontext.c().named_label(node, "#for_cond"));
                }
                else
                {
                    if (node->m_condition.has_value()
                        && node->m_condition.value()->m_evaled_const_value.has_value()
                        && !node->m_condition.value()->m_evaled_const_value.value().value_bool())
                    {
                        // Always false, skip body next and cond.
                        return OKAY;
                    }
                }
                m_ircontext.c().bind(
                    m_ircontext.c().named_label(node, "#for_begin"));

                // Loop begin
                m_ircontext.begin_loop_for(node);

                WO_CONTINUE_PROCESS(node->m_body);
                node->m_LANG_hold_state = AstFor::IR_HOLD_FOR_BODY_EVAL;
                return HOLD;

            case AstFor::IR_HOLD_FOR_BODY_EVAL:
                m_ircontext.end_loop();

                m_ircontext.c().bind(
                    m_ircontext.c().named_label(node, "#for_next"));

                if (node->m_step.has_value())
                {
                    m_ircontext.eval_and_ignore();
                    if (!pass_final_value(lex, node->m_step.value()))
                        return FAILED;
                }

                if (node->m_condition.has_value()
                    && !node->m_condition.value()->m_evaled_const_value.has_value())
                {
                    m_ircontext.c().bind(
                        m_ircontext.c().named_label(node, "#for_cond"));

                    auto binop_may_null = try_get_optimizable_comparison_binop(node->m_condition.value());
                    if (binop_may_null.has_value())
                    {
                        auto* binop = binop_may_null.value();
                        m_ircontext.begin_eval_readonly(binop->m_left->m_LANG_determined_type.value());
                        if (!pass_final_value(lex, binop->m_left))
                            return FAILED;
                        auto* left_val = m_ircontext.take_eval_result();

                        m_ircontext.begin_eval_readonly(binop->m_right->m_LANG_determined_type.value());
                        if (!pass_final_value(lex, binop->m_right))
                            return FAILED;
                        auto* right_val = m_ircontext.take_eval_result();

                        emit_optimized_jcc_direct(m_ircontext.c(), binop, left_val, right_val,
                            m_ircontext.c().named_label(node, "#for_begin"));
                    }
                    else
                    {
                        m_ircontext.begin_eval_readonly(m_origin_types.m_bool.m_type_instance);
                        if (!pass_final_value(lex, node->m_condition.value()))
                            return FAILED;

                        m_ircontext.c().jcc(
                            m_ircontext.take_eval_result(),
                            m_ircontext.c().named_label(node, "#for_begin"));
                    }
                }
                else
                {
                    // Must be dead loop here.
                    m_ircontext.c().jmp(
                        m_ircontext.c().named_label(node, "#for_begin"));
                }
                m_ircontext.c().bind(
                    m_ircontext.c().named_label(node, "#for_end"));

                break;
            default:
                wo_error("Unknown hold state.");
                break;
            }
        }
        else
        {
            // Failed, we still need to end the loop.
            if (node->m_LANG_hold_state == AstFor::IR_HOLD_FOR_BODY_EVAL)
                m_ircontext.end_loop();
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstForeach)
    {
        if (state == UNPROCESSED)
        {
            WO_CONTINUE_PROCESS(node->m_forloop_body);
            return HOLD;
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstBreak)
    {
        if (state == UNPROCESSED)
        {
            WO_CONTINUE_PROCESS_LIST(node->m_LANG_defer_instances);
            return HOLD;
        }
        else if (state == HOLD)
        {
            auto loop = m_ircontext.find_nearest_loop_content_label(node->m_label);
            // Loop has been checked in pass1.

            // WO_GENERATE_PDI_FOR(node);
            m_ircontext.c().jmp(loop.value()->m_break_label);
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstContinue)
    {
        if (state == UNPROCESSED)
        {
            WO_CONTINUE_PROCESS_LIST(node->m_LANG_defer_instances);
            return HOLD;
        }
        else if (state == HOLD)
        {
            auto loop = m_ircontext.find_nearest_loop_content_label(node->m_label);
            // Loop has been checked in pass1.

            m_ircontext.c().jmp(loop.value()->m_continue_label);
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstMatch)
    {
        if (state == UNPROCESSED)
        {
            // Clear stale IR state from prior compilation (REPL re-compile).
            for (auto* match_case : node->m_cases)
            {
                match_case->m_IR_matching_index_opnum_MUST_BE_CLEAR_FOR_REPL.reset();
                match_case->m_IR_matching_struct_opnum_MUST_BE_CLEAR_FOR_REPL.reset();
            }

            m_ircontext.begin_eval_readonly(node->m_matched_value->m_LANG_determined_type.value());
            if (!pass_final_value(lex, node->m_matched_value))
                return FAILED;

            // The union value is a struct: field 0 is the label.
            const woort_IRv2Value* const matching_value = m_ircontext.take_eval_result();
            const woort_IRv2Value* const matching_index = m_ircontext.c().index_struct(
                matching_value, 0, WOORT_IRv2_TYPE_INT);

            for (auto& match_case : node->m_cases)
            {
                match_case->m_IR_matching_index_opnum_MUST_BE_CLEAR_FOR_REPL = matching_index;
                match_case->m_IR_matching_struct_opnum_MUST_BE_CLEAR_FOR_REPL = matching_value;
                match_case->m_IR_match = node;
            }

            WO_CONTINUE_PROCESS_LIST(node->m_cases);

            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.c().panic(m_ircontext.c().const_string(
                "Bad label for union: '"
                + std::string(get_type_name(node->m_matched_value->m_LANG_determined_type.value()))
                + "', may be bad value returned by the external function."));

            m_ircontext.c().bind(m_ircontext.c().named_label(node, "#match_end"));
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstMatchCase)
    {
        if (state == UNPROCESSED)
        {
            if (node->m_LANG_case_label_or_takeplace.has_value())
                m_ircontext.c().jcc_cmp(
                    WOORT_IRv2_PRED_NE,
                    node->m_IR_matching_index_opnum_MUST_BE_CLEAR_FOR_REPL.value(),
                    m_ircontext.c().const_int(node->m_LANG_case_label_or_takeplace.value()),
                    m_ircontext.c().named_label(node, "#match_case_end"));

            if (node->m_pattern->node_type == AstBase::AST_PATTERN_UNION)
            {
                AstPatternUnion* pattern_union = static_cast<AstPatternUnion*>(node->m_pattern);
                if (pattern_union->m_field.has_value())
                {
                    AstPatternBase* pattern_base = pattern_union->m_field.value();

                    // The payload is field 1 of the union value.
                    update_pattern_storage_and_code_gen_passir(
                        lex,
                        pattern_base,
                        node->m_IR_matching_struct_opnum_MUST_BE_CLEAR_FOR_REPL.value(),
                        (uint32_t)1);
                }
            }
            else
            {
                wo_assert(node->m_pattern->node_type == AstBase::AST_PATTERN_TAKEPLACE);
            }

            WO_CONTINUE_PROCESS(node->m_body);
            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.c().jmp(m_ircontext.c().named_label(node->m_IR_match.value(), "#match_end"));
            m_ircontext.c().bind(m_ircontext.c().named_label(node, "#match_case_end"));
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstLabeled)
    {
        if (state == UNPROCESSED)
        {
            WO_CONTINUE_PROCESS(node->m_body);
            return HOLD;
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstVariableDefines)
    {
        if (state == UNPROCESSED)
        {
            if (node->m_attribute.has_value())
            {
                auto& attribute = node->m_attribute.value();
                if (attribute->m_lifecycle.has_value()
                    && attribute->m_lifecycle.value() == AstDeclareAttribue::lifecycle_attrib::STATIC)
                {
                    node->m_IR_static_init_flag = m_ircontext.c().global(WOORT_IRv2_TYPE_INT, nullptr);
                }
            }

            if (node->m_IR_static_init_flag.has_value())
            {
                /*
                    once _static_end  ALOAD flag != 0, or claimed by another thread

                    ..init..

                    astore flag = 2

                _static_end:
                */

                m_ircontext.c().once(
                    node->m_IR_static_init_flag.value(),
                    m_ircontext.c().named_label(node, "#static_end"));
            }

            WO_CONTINUE_PROCESS_LIST(node->m_definitions);
            return HOLD;
        }
        if (state == HOLD)
        {
            if (node->m_IR_static_init_flag.has_value())
            {
                m_ircontext.c().a_store(
                    node->m_IR_static_init_flag.value(),
                    m_ircontext.c().const_int(2));
                m_ircontext.c().bind(
                    m_ircontext.c().named_label(node, "#static_end"));
            }
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }

    namespace
    {
        // Whether a destructuring pattern binds no variable that needs storage.
        bool _check_pattern_all_no_need_storage(AstPatternBase* pattern)
        {
            switch (pattern->node_type)
            {
            case AstBase::AST_PATTERN_TAKEPLACE:
                return true; // No need storage.
            case AstBase::AST_PATTERN_SINGLE:
            {
                AstPatternSingle* pattern_single =
                    static_cast<AstPatternSingle*>(pattern);
                lang_Symbol* pattern_symbol = pattern_single->m_LANG_declared_symbol.value();

                wo_assert(pattern_symbol->m_symbol_kind == lang_Symbol::kind::VARIABLE
                    && !pattern_symbol->m_is_template);

                return !pattern_symbol->m_value_instance->IR_need_storage();
            }
            case AstBase::AST_PATTERN_TUPLE:
            {
                for (auto* sub_pattern : static_cast<AstPatternTuple*>(pattern)->m_fields)
                    if (!_check_pattern_all_no_need_storage(sub_pattern))
                        return false; // Need storage.
                return true; // No need storage.
            }
            case AstBase::AST_PATTERN_STRUCT:
            {
                for (auto* field : static_cast<AstPatternStruct*>(pattern)->m_fields)
                    if (!_check_pattern_all_no_need_storage(field->m_pattern))
                        return false; // Need storage.
                return true; // No need storage.
            }
            default:
                wo_error("Unknown pattern type.");
                return false; // Unknown pattern type.
            }
        }
    }

    WO_PASS_PROCESSER(AstVariableDefineItem)
    {
        wo_assert(state == UNPROCESSED);

        switch (node->m_pattern->node_type)
        {
        case AstBase::AST_PATTERN_TAKEPLACE:
            m_ircontext.eval_and_ignore();
            if (!pass_final_value(lex, node->m_init_value))
                // Failed
                return FAILED;

            return OKAY;
        case AstBase::AST_PATTERN_SINGLE:
        {
            // Might be constant, template.
            AstPatternSingle* pattern_single = static_cast<AstPatternSingle*>(node->m_pattern);
            lang_Symbol* pattern_symbol = pattern_single->m_LANG_declared_symbol.value();
            wo_assert(pattern_symbol->m_symbol_kind == lang_Symbol::kind::VARIABLE);

            if (pattern_symbol->m_is_template)
            {
                // Is template, walk through all the template instance;
                for (auto* template_instance :
                    pattern_symbol->m_template_value_instances->m_finished_instance_list)
                {
                    wo_assert(template_instance->m_state == lang_TemplateAstEvalStateValue::state::EVALUATED);

                    lang_ValueInstance* template_value_instance = template_instance->m_value_instance.get();
                    if (template_instance->m_constant_template_argument_have_unfinished_function)
                    {
                        bool bad_template_instance = false;

                        // Template argument may have non-constant-function, recheck here.
                        for (auto& argument : template_value_instance->m_instance_template_arguments.value())
                        {
                            if (!argument.m_constant.has_value())
                                continue;

                            auto constant = argument.m_constant.value().value_try_function();
                            if (!constant.has_value())
                                continue;

                            auto& captured_context = constant.value()->m_LANG_captured_context;
                            if (!captured_context.m_finished
                                || !captured_context.m_captured_variables.empty())
                            {
                                bad_template_instance = true;
                                break;
                            }
                        }

                        if (bad_template_instance)
                            // Skip bad instance.
                            continue;
                    }
                    if (!template_value_instance->IR_need_storage())
                    {
                        // No need storage.
                        //
                        // NOTE: unlike the storage branch below, this function
                        // branch has no dedup guard — m_IR_storage is never set
                        // for functions, so the has_value() check can't apply.
                        // In REPL mode the pre-passir sweep
                        // (codegen_template_value_instance_if_needed) may have
                        // already called pass_final_value for same-eval function
                        // instances, making this a redundant second emission.
                        // It is harmless: IR_need_storage() guarantees the
                        // function is a constant with empty captures, and
                        // eval_and_ignore() discards the result; the function
                        // body itself is deduplicated via
                        // m_processed_function_instance.

                        auto function = template_value_instance->m_determined_constant_or_function
                            .value().value_try_function();

                        if (function.has_value())
                        {
                            // We still eval the function to let compiler know the function.
                            m_ircontext.eval_and_ignore();
                            if (!pass_final_value(lex, function.value()))
                                // Failed
                                return FAILED;
                        }
                    }
                    else
                    {
                        //
                        // In REPL mode, the pre-passir sweep may have already
                        // allocated IR storage for this instance. Skip it.
                        if (template_value_instance->m_IR_storage.has_value())
                            continue;

                        const bool pvalue_boxing = begin_variable_init(
                            template_value_instance,
                            static_cast<AstValueBase*>(template_instance->m_ast));

                        if (!pass_final_value(lex, static_cast<AstValueBase*>(template_instance->m_ast)))
                            // Failed
                            return FAILED;

                        end_variable_init(template_value_instance, pvalue_boxing);
                    }
                }
            }
            else if (!pattern_symbol->m_value_instance->IR_need_storage())
            {
                // No need storage.
                auto function = pattern_symbol->m_value_instance->m_determined_constant_or_function
                    .value().value_try_function();

                if (function.has_value())
                {
                    m_ircontext.eval_and_ignore();
                    if (!pass_final_value(lex, function.value()))
                        // Failed
                        return FAILED;
                }
            }
            else
            {
                // Not template, but need storage.
                wo_assert(!pattern_symbol->m_value_instance->m_IR_storage.has_value());

                const bool pvalue_boxing = begin_variable_init(
                    pattern_symbol->m_value_instance,
                    static_cast<AstValueBase*>(node->m_init_value));

                if (!pass_final_value(lex, static_cast<AstValueBase*>(node->m_init_value)))
                    // Failed
                    return FAILED;

                end_variable_init(pattern_symbol->m_value_instance, pvalue_boxing);
            }
            return OKAY;
        }
        case AstBase::AST_PATTERN_TUPLE:
        case AstBase::AST_PATTERN_STRUCT:
        {
            if (_check_pattern_all_no_need_storage(node->m_pattern))
            {
                m_ircontext.eval_and_ignore();
                if (!pass_final_value(lex, node->m_init_value))
                    // Failed
                    return FAILED;
            }
            else
            {
                m_ircontext.begin_eval_readonly(node->m_init_value->m_LANG_determined_type.value());
                if (!pass_final_value(lex, node->m_init_value))
                    // Failed
                    return FAILED;

                const woort_IRv2Value* const result_value = m_ircontext.take_eval_result();

                bool update_result = update_pattern_storage_and_code_gen_passir(
                    lex, node->m_pattern, result_value, std::nullopt);

                if (!update_result)
                    return FAILED;
            }
            return OKAY;
        }
        default:
            wo_error("Unknown pattern type.");
            return FAILED; // Unknown pattern type.
        }
    }
    WO_PASS_PROCESSER(AstReturn)
    {
        if (state == UNPROCESSED)
        {
            // Clear stale IR state from prior compilation (REPL re-compile).
            node->m_IR_return_value_may_none_MUST_BE_CLEAR_FOR_REPL.reset();

            if (node->m_value.has_value())
            {
                // Outside a function is the entry, which returns an int.
                lang_TypeInstance* const expect_type =
                    node->m_LANG_belong_function_may_null_if_outside.has_value()
                        ? node->m_LANG_belong_function_may_null_if_outside.value()->m_LANG_determined_return_type.value()
                        : m_origin_types.m_int.m_type_instance;

                // The value goes first: the deferred blocks run after it is computed.
                m_ircontext.begin_eval_readonly(expect_type);
                if (!pass_final_value(lex, node->m_value.value()))
                    return FAILED;

                node->m_IR_return_value_may_none_MUST_BE_CLEAR_FOR_REPL.emplace(
                    m_ircontext.take_eval_result());
            }

            WO_CONTINUE_PROCESS_LIST(node->m_LANG_defer_instances);
            return HOLD;
        }
        else if (state == HOLD)
        {
            IRCompiler& c = m_ircontext.c();

            if (!node->m_LANG_belong_function_may_null_if_outside.has_value())
            {
                // Outside a function is the entry, which returns an int: the
                // value is the exit code of the program, a bare `return` gives 0.
                if (node->m_IR_return_value_may_none_MUST_BE_CLEAR_FOR_REPL.has_value())
                    c.ret(c.convert(
                        node->m_IR_return_value_may_none_MUST_BE_CLEAR_FOR_REPL.value(),
                        WOORT_IRv2_TYPE_INT));
                else
                    c.ret(c.const_int(0));
            }
            else
            {
                ast::AstValueFunction* const function =
                    node->m_LANG_belong_function_may_null_if_outside.value();

                const optional<woort_IRv2Type> return_type =
                    convert_lang_type_to_irv2(function->m_LANG_determined_return_type.value());

                /* OPTIONAL */ const woort_IRv2Value* value = nullptr;
                if (return_type.has_value())
                {
                    value = node->m_IR_return_value_may_none_MUST_BE_CLEAR_FOR_REPL.value();
                    wo_assert(value != nullptr);
                    value = c.convert(value, return_type.value());
                }

                c.ret(value);
            }
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstNop)
    {
        wo_assert(state == UNPROCESSED);

        m_ircontext.c().nop();

        return OKAY;
    }


    namespace
    {
        struct REPLEchoIRGenerator
        {
            using TypeWalkingSet = unordered_set<lang_TypeInstance*>;

            struct TypewalkGuard
            {
                TypewalkGuard(const TypewalkGuard&) = delete;
                TypewalkGuard(TypewalkGuard&&) = delete;
                TypewalkGuard& operator = (const TypewalkGuard&) = delete;
                TypewalkGuard& operator = (TypewalkGuard&&) = delete;

                lang_TypeInstance* m_walking_type;
                TypeWalkingSet* m_walking_set;

                TypewalkGuard(
                    lang_TypeInstance* walking_type,
                    TypeWalkingSet* walking_set)
                    : m_walking_type(walking_type)
                    , m_walking_set(walking_set)
                {
                }
                ~TypewalkGuard()
                {
                    (void)m_walking_set->erase(m_walking_type);
                }
            };

            static bool is_type_contain_struct(
                lang_TypeInstance* t, TypeWalkingSet& walked_set)
            {
                // Recursive type.
                if (!walked_set.insert(t).second)
                    return false;

                TypewalkGuard g(t, &walked_set);
                (void)g;

                auto* const determined_type = t->get_determined_type().value();
                switch (determined_type->m_base_type)
                {
                case lang_TypeInstance::DeterminedType::base_type::TUPLE:
                case lang_TypeInstance::DeterminedType::base_type::STRUCT:
                case lang_TypeInstance::DeterminedType::base_type::UNION:
                    return true;
                    /* ============== */

                case lang_TypeInstance::DeterminedType::base_type::DICTIONARY:
                case lang_TypeInstance::DeterminedType::base_type::MAPPING:
                    return is_type_contain_struct(
                        determined_type->m_external_type_description.m_dictionary_or_mapping->m_key_type, walked_set)
                        || is_type_contain_struct(
                            determined_type->m_external_type_description.m_dictionary_or_mapping->m_value_type, walked_set);
                case lang_TypeInstance::DeterminedType::base_type::ARRAY:
                case lang_TypeInstance::DeterminedType::base_type::VECTOR:
                    return is_type_contain_struct(
                        determined_type->m_external_type_description.m_array_or_vector->m_element_type, walked_set);
                default:
                    return false;
                }
            }

            /*
                The REPL echo calls natives of the builtin library. The woostd_repl_print_*
                ones are variadic: argument 0 is the number of the arguments after it,
                argument 1 is the session's REPL printer, then come the values.
            */
            static woort_IRv2Native* echo_normal(IRCompiler* c)
            {
                return c->native(
                    rslib_extern_symbols::g_builtin_repl_print_normal,
                    nullopt, nullptr, nullptr);
            }

            static woort_IRv2Native* echo_debug(IRCompiler* c)
            {
                return c->native(
                    rslib_extern_symbols::g_builtin_repl_print_debug,
                    nullopt, nullptr, nullptr);
            }

            // Prints a literal (already-interned) string via echo.
            static void emit_echo_str(
                IRCompiler* c,
                woort_IRv2Native* echo,
                const woort_IRv2Value* repl_printer,
                std::string_view str)
            {
                c->call_native(echo, { c->const_int(2), repl_printer, c->const_string(str) });
            }

            static void emit_tuple_display(
                IRCompiler* c,
                woort_IRv2Native* echo,
                const woort_IRv2Value* repl_printer,
                const woort_IRv2Value* tuple_value,
                const lang_TypeInstance::DeterminedType* dt)
            {
                emit_echo_str(c, echo, repl_printer, "(");

                uint32_t idx = 0;
                for (auto* elem_type_instance : dt->m_external_type_description.m_tuple->m_element_types)
                {
                    if (idx != 0)
                    {
                        emit_echo_str(c, echo, repl_printer, ", ");
                    }

                    const woort_IRv2Value* const elem_value = c->index_struct(
                        tuple_value,
                        idx,
                        convert_lang_type_to_irv2_slot(elem_type_instance));

                    generate_ir_displayer(c, repl_printer, elem_value, elem_type_instance);
                    ++idx;
                }

                emit_echo_str(c, echo, repl_printer, ")");
            }

            static void emit_struct_display(
                IRCompiler* c,
                woort_IRv2Native* echo,
                const woort_IRv2Value* repl_printer,
                const woort_IRv2Value* struct_value,
                const lang_TypeInstance::DeterminedType* dt)
            {
                emit_echo_str(c, echo, repl_printer, "struct{");

                vector<pair<wo_pstring_t,
                    const lang_TypeInstance::DeterminedType::Struct::StructMember*>>
                    sorted_members;
                for (const auto& [name, member] :
                    dt->m_external_type_description.m_struct->m_member_types)
                {
                    sorted_members.emplace_back(name, &member);
                }
                sort(sorted_members.begin(), sorted_members.end(),
                    [](const auto& a, const auto& b)
                    { return a.second->m_offset < b.second->m_offset; });

                bool first = true;
                for (auto& [name, member] : sorted_members)
                {
                    if (!first)
                    {
                        emit_echo_str(c, echo, repl_printer, ", ");
                    }

                    c->call_native(echo, {
                        c->const_int(3),
                        repl_printer,
                        c->const_string(*name),
                        c->const_string("= ") });

                    const woort_IRv2Value* const member_value = c->index_struct(
                        struct_value,
                        (uint32_t)member->m_offset,
                        convert_lang_type_to_irv2_slot(member->m_member_type));

                    generate_ir_displayer(c, repl_printer, member_value, member->m_member_type);
                    first = false;
                }

                emit_echo_str(c, echo, repl_printer, "}");
            }

            static void emit_union_display(
                IRCompiler* c,
                woort_IRv2Native* echo,
                const woort_IRv2Value* repl_printer,
                const woort_IRv2Value* union_value,
                lang_TypeInstance* t,
                const lang_TypeInstance::DeterminedType* dt)
            {
                // The union value is a struct: field 0 is the label, field 1 the item.
                const woort_IRv2Value* const tag =
                    c->index_struct(union_value, 0, WOORT_IRv2_TYPE_INT);

                vector<pair<wo_pstring_t,
                    const lang_TypeInstance::DeterminedType::Union::UnionMember*>>
                    sorted_labels;
                for (const auto& [name, member] :
                    dt->m_external_type_description.m_union->m_union_label)
                {
                    sorted_labels.emplace_back(name, &member);
                }
                sort(sorted_labels.begin(), sorted_labels.end(),
                    [](const auto& a, const auto& b)
                    { return a.second->m_label < b.second->m_label; });

                const std::string type_prefix = *t->m_symbol->m_name + "::";

                IRLabel* const union_display_end = c->new_label();

                for (const auto& [label_name, member] : sorted_labels)
                {
                    IRLabel* const next_check = c->new_label();

                    c->jcc_cmp(
                        WOORT_IRv2_PRED_NE,
                        tag,
                        c->const_int((woort_Int)member->m_label),
                        next_check);

                    emit_echo_str(c, echo, repl_printer, type_prefix);
                    emit_echo_str(c, echo, repl_printer, *label_name);

                    if (member->m_item_type.has_value())
                    {
                        emit_echo_str(c, echo, repl_printer, "(");

                        const woort_IRv2Value* const item_value = c->index_struct(
                            union_value,
                            1,
                            convert_lang_type_to_irv2_slot(member->m_item_type.value()));

                        generate_ir_displayer(c, repl_printer, item_value, member->m_item_type.value());

                        emit_echo_str(c, echo, repl_printer, ")");
                    }

                    c->jmp(union_display_end);
                    c->bind(next_check);
                }

                emit_echo_str(c, echo, repl_printer, "<bad union>");

                c->bind(union_display_end);
            }

            static void emit_dict_mapping_display(
                IRCompiler* c,
                woort_IRv2Native* echo,
                const woort_IRv2Value* repl_printer,
                const woort_IRv2Value* dict_value,
                const lang_TypeInstance::DeterminedType* dt)
            {
                emit_echo_str(c, echo, repl_printer, "{");

                lang_TypeInstance* const key_type =
                    dt->m_external_type_description.m_dictionary_or_mapping->m_key_type;
                lang_TypeInstance* const value_type =
                    dt->m_external_type_description.m_dictionary_or_mapping->m_value_type;

                // keys = map_keys(dict)
                woort_IRv2Native* const map_keys = c->native(
                    rslib_extern_symbols::g_builtin_map_keys, WOORT_IRv2_TYPE_VEC, nullptr, nullptr);
                const woort_IRv2Value* const dict_keys = c->call_native(map_keys, { dict_value });

                // len = array_len(keys)
                woort_IRv2Native* const array_len = c->native(
                    rslib_extern_symbols::g_builtin_array_len, WOORT_IRv2_TYPE_INT, nullptr, nullptr);
                const woort_IRv2Value* const dict_len = c->call_native(array_len, { dict_keys });

                // for (i = 0; i < len; ++i) { [", " if i != 0] key display ": " value display }
                woort_IRv2Variable* const dict_i = c->variable(WOORT_IRv2_TYPE_INT, nullptr);
                c->store_var(dict_i, c->const_int(0));

                IRLabel* const loop_begin = c->new_label();
                IRLabel* const comma_end = c->new_label();

                c->bind(loop_begin);

                // A comma before every pair but the first.
                c->jcc_cmp(WOORT_IRv2_PRED_EQ, c->load_var(dict_i), c->const_int(0), comma_end);
                emit_echo_str(c, echo, repl_printer, ", ");
                c->bind(comma_end);

                // key = keys[i]
                const woort_IRv2Value* const dict_key = c->index_vec(
                    dict_keys,
                    c->load_var(dict_i),
                    convert_lang_type_to_irv2_slot(key_type));

                // Display key
                generate_ir_displayer(c, repl_printer, dict_key, key_type);

                emit_echo_str(c, echo, repl_printer, ": ");

                // val = dict[key]
                const woort_IRv2Value* const dict_val = c->index_map(
                    dict_value, c->box(dict_key), WOORT_IRv2_TYPE_DYN);

                // Display value
                generate_ir_displayer(c, repl_printer, dict_val, value_type);

                c->store_var(dict_i, c->add(c->load_var(dict_i), c->const_int(1)));

                c->jcc_cmp(WOORT_IRv2_PRED_LT, c->load_var(dict_i), dict_len, loop_begin);

                emit_echo_str(c, echo, repl_printer, "}");
            }

            static void emit_array_vector_display(
                IRCompiler* c,
                woort_IRv2Native* echo,
                const woort_IRv2Value* repl_printer,
                const woort_IRv2Value* vec_value,
                const lang_TypeInstance::DeterminedType* dt)
            {
                emit_echo_str(c, echo, repl_printer, "[");

                // len = array_len(vec)
                woort_IRv2Native* const array_len = c->native(
                    rslib_extern_symbols::g_builtin_array_len, WOORT_IRv2_TYPE_INT, nullptr, nullptr);
                const woort_IRv2Value* const vec_len = c->call_native(array_len, { vec_value });

                woort_IRv2Variable* const vec_i = c->variable(WOORT_IRv2_TYPE_INT, nullptr);
                c->store_var(vec_i, c->const_int(0));

                IRLabel* const loop_begin = c->new_label();
                IRLabel* const comma_end = c->new_label();

                c->bind(loop_begin);

                // A comma before every element but the first.
                c->jcc_cmp(WOORT_IRv2_PRED_EQ, c->load_var(vec_i), c->const_int(0), comma_end);
                emit_echo_str(c, echo, repl_printer, ", ");
                c->bind(comma_end);

                const woort_IRv2Value* const element = c->index_vec(
                    vec_value,
                    c->load_var(vec_i),
                    convert_lang_type_to_irv2_slot(dt->m_external_type_description.m_array_or_vector->m_element_type));

                generate_ir_displayer(
                    c,
                    repl_printer,
                    element,
                    dt->m_external_type_description.m_array_or_vector->m_element_type);

                c->store_var(vec_i, c->add(c->load_var(vec_i), c->const_int(1)));

                c->jcc_cmp(WOORT_IRv2_PRED_LT, c->load_var(vec_i), vec_len, loop_begin);

                emit_echo_str(c, echo, repl_printer, "]");
            }

            // Displays value, of type t, through the REPL printer.
            static void generate_ir_displayer(
                IRCompiler* c,
                const woort_IRv2Value* repl_printer,
                const woort_IRv2Value* value,
                lang_TypeInstance* t)
            {
                TypeWalkingSet walking_set;
                if (!is_type_contain_struct(t, walking_set))
                {
                    // No aggregate to walk: display it directly via debug_print.
                    if (t->is_based_on_void_in_IR())
                    {
                        emit_echo_str(c, echo_normal(c), repl_printer, "(void)");
                    }
                    else
                    {
                        // debug_print(printer, value)
                        c->call_native(echo_debug(c), { c->const_int(2), repl_printer, c->box(value) });
                    }
                    return;
                }

                woort_IRv2Native* const echo = echo_normal(c);

                auto* const determined_type = t->get_determined_type().value();

                // The value may arrive as a DYN box: the echoed expression is
                // evaluated boxed, and an element read out of a VEC or a MAP is
                // boxed too unless it is a primitive. The displays below index
                // the value as the container its type names, and a box is no
                // container for woort_IRv2_index_*(), so take it out of the box first.
                if (value != nullptr && woort_IRv2_type_of(value) == WOORT_IRv2_TYPE_DYN)
                {
                    // A GC reference is its own box: this only checks the type.
                    value = c->unbox(value, convert_lang_type_to_irv2_slot(t));
                }

                switch (determined_type->m_base_type)
                {
                case lang_TypeInstance::DeterminedType::base_type::TUPLE:
                    emit_tuple_display(c, echo, repl_printer, value, determined_type);
                    break;
                case lang_TypeInstance::DeterminedType::base_type::STRUCT:
                    emit_struct_display(c, echo, repl_printer, value, determined_type);
                    break;
                case lang_TypeInstance::DeterminedType::base_type::UNION:
                    emit_union_display(c, echo, repl_printer, value, t, determined_type);
                    break;
                case lang_TypeInstance::DeterminedType::base_type::DICTIONARY:
                case lang_TypeInstance::DeterminedType::base_type::MAPPING:
                    emit_dict_mapping_display(c, echo, repl_printer, value, determined_type);
                    break;
                case lang_TypeInstance::DeterminedType::base_type::ARRAY:
                case lang_TypeInstance::DeterminedType::base_type::VECTOR:
                    emit_array_vector_display(c, echo, repl_printer, value, determined_type);
                    break;
                default:
                    wo_error("Cannot be here.");
                }
            }
        };
    } // namespace

    WO_PASS_PROCESSER(AstEchoForREPL)
    {
        wo_assert(state == UNPROCESSED);

        m_ircontext.begin_eval_readonly_box();
        if (!pass_final_value(lex, node->m_expression))
            return FAILED;

        // Load the session REPL printer pointer as an integer constant so the
        // woostd_repl_print_* native functions receive it (slot 1) ahead of the
        // echoed values. m_repl_context is always set for REPL AST nodes.
        const woort_IRv2Value* const repl_printer = m_ircontext.c().const_int(
            (woort_Int)(uintptr_t)m_repl_context.value()->m_repl_printer.value());

        REPLEchoIRGenerator::generate_ir_displayer(
            &m_ircontext.c(),
            repl_printer,
            m_ircontext.take_eval_result(),
            node->m_expression->m_LANG_determined_type.value());

        return OKAY;
    }
#undef WO_PASS_PROCESSER
#define WO_PASS_PROCESSER(AST) WO_PASS_PROCESSER_IMPL(AST, passir_B)
    WO_PASS_PROCESSER(AstValueLiteral)
    {
        wo_error("Should not be here.");
        return OKAY;
    }
    WO_PASS_PROCESSER(AstValueTypeid)
    {
        wo_error("Should not be here.");
        return OKAY;
    }

    /*
        Takes the results of the last `count` evaluated children: they come back
        last evaluated on top. A child may hand over several values (an unpack),
        they are appended in order.
    */
    static void take_eval_values(
        BytecodeGenerateContext& ctx,
        size_t count,
        std::vector<const woort_IRv2Value*>& out)
    {
        std::vector<std::vector<const woort_IRv2Value*>> results(count);
        for (size_t i = count; i-- > 0; )
            results[i] = ctx.take_eval_results();

        for (const auto& result : results)
            out.insert(out.end(), result.begin(), result.end());
    }

    /*
        The closure of a function literal: a constant when it captures nothing,
        otherwise it is built here, from what the captured variables hold at this
        point.
    */
    static const woort_IRv2Value* make_closure(LangContext& lang, ast::AstValueFunction* node)
    {
        if (node->m_LANG_captured_context.m_captured_variables.empty())
            return lang.function_value(node);

        woort_IRv2Function* const ir_function = lang.ir_function_of(node);
        if (ir_function == nullptr)
            return nullptr;

        // Captures are copied by value, in the order the callee reads them.
        std::vector<const woort_IRv2Value*> captures;
        for (const auto& [captured_from_value, _useless] : node->m_LANG_captured_context.m_captured_variables)
        {
            (void)_useless;

            captures.push_back(lang.m_ircontext.load_storage(
                captured_from_value->m_IR_storage.value(),
                captured_from_value->m_determined_type.value()));
        }

        return lang.m_ircontext.c().mk_closure(ir_function, captures);
    }

    WO_PASS_PROCESSER(AstValueFunction)
    {
        wo_assert(state == UNPROCESSED);

        m_ircontext.m_being_used_function_instance.insert(node);

        m_ircontext.apply_eval_result(
            [&](BytecodeGenerateContext::EvalResult& result)
            {
                result.deliver(m_ircontext, make_closure(*this, node), node->m_LANG_determined_type.value());
            });

        return OKAY;
    }
    WO_PASS_PROCESSER(AstValueTuple)
    {
        if (state == UNPROCESSED)
        {
            // The fields in the order written; the process stack runs the last pushed first.
            for (auto rit_field = node->m_elements.rbegin(); rit_field != node->m_elements.rend(); ++rit_field)
            {
                m_ircontext.begin_eval_readonly_if_not_ignore((*rit_field)->m_LANG_determined_type.value());
                WO_CONTINUE_PROCESS(*rit_field);
            }
            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.apply_eval_result(
                [&](BytecodeGenerateContext::EvalResult& result)
                {
                    vector<const woort_IRv2Value*> elements;
                    take_eval_values(m_ircontext, node->m_elements.size(), elements);

                    result.deliver(m_ircontext,
                        m_ircontext.c().mk_struct(elements),
                        node->m_LANG_determined_type.value());
                });
        }

        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueDictOrMap)
    {
        if (state == UNPROCESSED)
        {
            auto* const dict_info = node->m_LANG_determined_type.value()
                ->get_determined_type().value()
                ->m_external_type_description.m_dictionary_or_mapping;

            // Each key, then its value, in the order written; the process stack runs the last pushed first.
            for (auto rit_field = node->m_elements.rbegin(); rit_field != node->m_elements.rend(); ++rit_field)
            {
                m_ircontext.begin_eval_readonly_if_not_ignore(dict_info->m_value_type);
                WO_CONTINUE_PROCESS((*rit_field)->m_value);

                m_ircontext.begin_eval_readonly_if_not_ignore(dict_info->m_key_type);
                WO_CONTINUE_PROCESS((*rit_field)->m_key);
            }
            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.apply_eval_result(
                [&](BytecodeGenerateContext::EvalResult& result)
                {
                    // Keys and values, one after the other: the lowering boxes them.
                    vector<const woort_IRv2Value*> items;
                    take_eval_values(m_ircontext, node->m_elements.size() * 2, items);

                    result.deliver(m_ircontext,
                        m_ircontext.c().mk_map(items),
                        node->m_LANG_determined_type.value());
                });
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueArrayOrVec)
    {
        if (state == UNPROCESSED)
        {
            lang_TypeInstance* const elem_type = node->m_LANG_determined_type.value()
                ->get_determined_type().value()
                ->m_external_type_description.m_array_or_vector->m_element_type;

            // The elements in the order written; the process stack runs the last pushed first.
            for (auto rit_field = node->m_elements.rbegin(); rit_field != node->m_elements.rend(); ++rit_field)
            {
                m_ircontext.begin_eval_readonly_if_not_ignore(elem_type);
                WO_CONTINUE_PROCESS(*rit_field);
            }
            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.apply_eval_result(
                [&](BytecodeGenerateContext::EvalResult& result)
                {
                    // The lowering boxes the elements.
                    vector<const woort_IRv2Value*> elements;
                    take_eval_values(m_ircontext, node->m_elements.size(), elements);

                    result.deliver(m_ircontext,
                        m_ircontext.c().mk_vec(elements),
                        node->m_LANG_determined_type.value());
                });
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueFunctionCall)
    {
        if (state == UNPROCESSED)
        {
            // Clear stale IR state from prior compilation (REPL re-compile).
            node->m_IR_invoking_function_near.reset();

            if (node->m_function->node_type == AstBase::AST_VALUE_VARIABLE)
            {
                AstValueVariable* func_var = static_cast<AstValueVariable*>(node->m_function);
                if (func_var->m_LANG_variable_instance.value()->m_determined_constant_or_function.has_value())
                {
                    // A function that captures nothing can be called directly.
                    // But in REPL, skip the direct call for functions emitted in a
                    // prior eval: those must go through a FAR-CALL closure that
                    // references the prior CodeEnv, rather than being re-emitted in
                    // this CodeEnv.
                    auto func_opt = func_var->m_LANG_variable_instance.value()->
                        m_determined_constant_or_function.value().value_try_function();
                    if (func_opt.has_value()
                        && (!m_repl_context.has_value()
                            || m_repl_context.value()->m_prior_function_bytecode.find(func_opt.value())
                                == m_repl_context.value()->m_prior_function_bytecode.end()))
                    {
                        node->m_IR_invoking_function_near.emplace(func_opt.value());
                    }
                }
            }
            else if (node->m_function->node_type == AstBase::AST_VALUE_FUNCTION)
            {
                AstValueFunction* invoking_target_function = static_cast<AstValueFunction*>(node->m_function);
                if (invoking_target_function->m_LANG_captured_context.m_captured_variables.empty())
                {
                    // No captured variables, we can call near.
                    node->m_IR_invoking_function_near = invoking_target_function;

                    // What ever, we still need compiler known this function.
                    m_ircontext.eval_and_ignore();
                    WO_CONTINUE_PROCESS(node->m_function);
                }
            }

            if (node->m_IR_invoking_function_near.has_value())
            {
                ast::AstValueFunction* const function = node->m_IR_invoking_function_near.value();
                m_ircontext.m_being_used_function_instance.insert(function);

                // A script function needs its IRv2 function before anything can call it.
                if (!function->m_LANG_extern_information.has_value()
                    && ir_function_of(function) == nullptr)
                {
                    return FAILED;
                }
            }

            // Evaluation order: the callee, then the arguments from left to right.
            // The process stack runs what was pushed last first.
            auto* const signature = node->m_function->m_LANG_determined_type.value()
                ->get_determined_type().value()->m_external_type_description.m_function;
            const size_t named_param_count = signature->m_param_types.size();
            const size_t argument_count = node->m_arguments.size();

            std::vector<std::optional<lang_TypeInstance*>> arg_expect_types(argument_count);
            size_t pos = 0;
            for (size_t i = 0; i < argument_count; ++i)
            {
                ast::AstValueBase* const argument = node->m_arguments[i];
                if (argument->node_type == AstBase::AST_FAKE_VALUE_UNPACK)
                {
                    auto* const unpack_dt = static_cast<AstFakeValueUnpack*>(argument)
                        ->m_unpack_value->m_LANG_determined_type.value()
                        ->get_determined_type().value();
                    arg_expect_types[i] = argument->m_LANG_determined_type.value();
                    if (unpack_dt->m_base_type == lang_TypeInstance::DeterminedType::TUPLE)
                        pos += unpack_dt->m_external_type_description.m_tuple->m_element_types.size();
                    else
                    {
                        const auto& unpack_req =
                            static_cast<AstFakeValueUnpack*>(argument)->m_LANG_need_to_be_unpack_count.value();
                        if (unpack_req.m_unpack_all)
                            pos = named_param_count;
                        else
                            pos += unpack_req.m_require_unpack_count;
                    }
                }
                else
                {
                    if (pos < named_param_count)
                        arg_expect_types[i] = signature->m_param_types[pos];
                    else
                        arg_expect_types[i] = std::nullopt;
                    ++pos;
                }
            }

            for (size_t i = argument_count; i-- > 0; )
            {
                // An argument is evaluated whatever the upper level wants: the call must see its value.
                if (arg_expect_types[i].has_value())
                    m_ircontext.begin_eval_readonly(arg_expect_types[i].value());
                else
                    m_ircontext.begin_eval_readonly_box();

                WO_CONTINUE_PROCESS(node->m_arguments[i]);
            }

            if (!node->m_IR_invoking_function_near.has_value())
            {
                // The callee is a value of its own.
                m_ircontext.begin_eval_readonly(node->m_function->m_LANG_determined_type.value());
                WO_CONTINUE_PROCESS(node->m_function);
            }

            node->m_LANG_hold_state = AstValueFunctionCall::IR_HOLD_FOR_NORMAL_CALL;
            return HOLD;
        }
        else if (state == HOLD)
        {
            switch (node->m_LANG_hold_state)
            {
            case AstValueFunctionCall::IR_HOLD_FOR_NORMAL_CALL:
            {
                IRCompiler& c = m_ircontext.c();

                // The arguments, in order; each is the list of values it handed over.
                const size_t argument_count = node->m_arguments.size();
                std::vector<std::vector<const woort_IRv2Value*>> argument_values(argument_count);
                for (size_t i = argument_count; i-- > 0; )
                    argument_values[i] = m_ircontext.take_eval_results();

                const woort_IRv2Value* callee = nullptr;
                woort_IRv2Function* script_target = nullptr;
                woort_IRv2Native* native_target = nullptr;

                if (node->m_IR_invoking_function_near.has_value())
                {
                    ast::AstValueFunction* const function = node->m_IR_invoking_function_near.value();
                    if (function->m_LANG_extern_information.has_value())
                    {
                        const LangContext::ExternFunction extern_function =
                            resolve_extern_function(function);

                        native_target = c.native(
                            extern_function.m_function,
                            convert_lang_type_to_irv2(node->m_LANG_determined_type.value()),
                            extern_function.m_library_name,
                            extern_function.m_symbol_name);
                    }
                    else
                        script_target = ir_function_of(function);
                }
                else
                {
                    // The callee was evaluated first: it is the furthest down.
                    callee = m_ircontext.take_eval_result();
                }

                auto emit_invoke_call = [&]() -> const woort_IRv2Value*
                {
                    auto* const signature = node->m_function->m_LANG_determined_type.value()
                        ->get_determined_type().value()->m_external_type_description.m_function;
                    const size_t named_param_count = signature->m_param_types.size();

                    std::vector<const woort_IRv2Value*> args;

                    // The count argument of a variadic callee is the number of its
                    // other arguments. woort_IRv2_call() adds it for a script function
                    // of this compile; otherwise it is passed here, unless a run-time
                    // spread makes IRv2 compute it.
                    const bool callee_is_script = script_target != nullptr;
                    const bool callee_is_variadic = signature->m_is_variadic;
                    const bool has_runtime_spread = node->m_LANG_has_runtime_full_unpackargs;

                    if (!callee_is_script && callee_is_variadic && !has_runtime_spread)
                    {
                        args.push_back(c.const_int(
                            (woort_Int)node->m_LANG_certenly_function_argument_count));
                    }

                    size_t position = 0;
                    for (size_t i = 0; i < argument_count; ++i)
                    {
                        const bool is_unpack =
                            node->m_arguments[i]->node_type == AstBase::AST_FAKE_VALUE_UNPACK;

                        for (const woort_IRv2Value* const value : argument_values[i])
                        {
                            if (is_unpack && c.is_spread(value))
                            {
                                // The spread decided how each of its values is passed.
                                args.push_back(value);

                                auto* const unpack_ast = static_cast<AstFakeValueUnpack*>(node->m_arguments[i]);
                                auto* const unpack_dt = unpack_ast->m_unpack_value->m_LANG_determined_type.value()
                                    ->get_determined_type().value();
                                if (unpack_dt->m_base_type == lang_TypeInstance::DeterminedType::TUPLE)
                                    position += unpack_dt->m_external_type_description.m_tuple->m_element_types.size();
                                else
                                {
                                    const auto& unpack_req = unpack_ast->m_LANG_need_to_be_unpack_count.value();
                                    position = unpack_req.m_unpack_all
                                        ? named_param_count
                                        : position + unpack_req.m_require_unpack_count;
                                }
                            }
                            else if (position < named_param_count)
                            {
                                // A named parameter gets the value as its declared type.
                                args.push_back(c.convert(
                                    value,
                                    convert_lang_type_to_irv2_slot(signature->m_param_types[position])));
                                ++position;
                            }
                            else
                            {
                                // A variadic argument is already boxed by begin_eval_readonly_box().
                                wo_assert(woort_IRv2_type_of(value) == WOORT_IRv2_TYPE_DYN);
                                args.push_back(value);
                                ++position;
                            }
                        }
                    }

                    const optional<woort_IRv2Type> result_type =
                        convert_lang_type_to_irv2(node->m_LANG_determined_type.value());

                    const woort_IRv2Value* const returned =
                        script_target != nullptr ? c.call(script_target, args)
                        : native_target != nullptr ? c.call_native(native_target, args)
                        : c.call_value(callee, result_type, args);

                    // A call without result has nothing to hand over.
                    return result_type.has_value() ? returned : nullptr;
                };

                if (m_ircontext.is_eval_result_just_ignored())
                {
                    // The call happens for its side effects only.
                    emit_invoke_call();
                    m_ircontext.failed_eval_result();
                }
                else
                {
                    m_ircontext.apply_eval_result(
                        [&](BytecodeGenerateContext::EvalResult& result)
                        {
                            result.deliver(m_ircontext, emit_invoke_call(), node->m_LANG_determined_type.value());
                        });
                }

                break;
            }
            default:
                break;
            }
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueVariable)
    {
        wo_assert(state == UNPROCESSED);

        lang_ValueInstance* value_instance = node->m_LANG_variable_instance.value();
        wo_assert(value_instance->IR_need_storage());

        if (!value_instance->m_IR_storage.has_value())
        {
            lex.record_lang_error(lexer::msglevel_t::error, node,
                diagnose::lang2::err_variable_storage_not_determined{value_instance});

            if (value_instance->m_symbol->m_symbol_declare_ast.has_value())
                lex.record_lang_error(lexer::msglevel_t::infom,
                    value_instance->m_symbol->m_symbol_declare_ast.value(),
                    diagnose::lang1::info_symbol_named_defined_here{get_value_name(value_instance)});

            return FAILED;
        }

        m_ircontext.apply_eval_result(
            [&](BytecodeGenerateContext::EvalResult& result)
            {
                lang_TypeInstance* const type_instance = node->m_LANG_determined_type.value();

                if (!convert_lang_type_to_irv2(type_instance).has_value())
                {
                    // Void or nothing value has no runtime representation of its own.
                    result.deliver(m_ircontext, nullptr, type_instance);
                    return;
                }

                result.deliver(m_ircontext,
                    m_ircontext.load_storage(value_instance->m_IR_storage.value(), type_instance),
                    type_instance);
            });

        return OKAY;
    }
    WO_PASS_PROCESSER(AstValueMarkAsMutable)
    {
        if (state == UNPROCESSED)
        {
            m_ircontext.eval_for_upper();
            WO_CONTINUE_PROCESS(node->m_marked_value);
            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.cleanup_for_eval_upper();
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueMarkAsImmutable)
    {
        if (state == UNPROCESSED)
        {
            m_ircontext.eval_for_upper();
            WO_CONTINUE_PROCESS(node->m_marked_value);
            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.cleanup_for_eval_upper();
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueTypeCheckAssert)
    {
        if (state == UNPROCESSED)
        {
            if (node->m_IR_dynamic_need_runtime_check)
                m_ircontext.begin_eval_readonly_if_not_ignore(
                    m_origin_types.m_dynamic.m_type_instance);
            else
                m_ircontext.eval_for_upper_as_type(node->m_LANG_determined_type.value());

            WO_CONTINUE_PROCESS(node->m_check_value);
            return HOLD;
        }
        else if (state == HOLD)
        {
            if (node->m_IR_dynamic_need_runtime_check)
            {
                m_ircontext.apply_eval_result(
                    [&](BytecodeGenerateContext::EvalResult& result)
                    {
                        const woort_IRv2Value* const value_to_check = m_ircontext.take_eval_result();
                        const woort_IRv2Type target_type = convert_lang_type_to_irv2(
                            node->m_check_type->m_LANG_determined_type.value()).value();

                        if (result.m_boxed)
                        {
                            // The dynamic value is what is wanted: only its type has to be made sure of.
                            m_ircontext.c().assert_type(value_to_check, target_type);
                            result.deliver(m_ircontext,
                                value_to_check,
                                m_origin_types.m_dynamic.m_type_instance);
                        }
                        else
                        {
                            result.deliver(m_ircontext,
                                m_ircontext.c().unbox(value_to_check, target_type),
                                node->m_LANG_determined_type.value());
                        }
                    });
            }
            else
                m_ircontext.cleanup_for_eval_upper();
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueTypeCheckIs)
    {
        // Only dynamic check can be here.
        if (state == UNPROCESSED)
        {
            wo_assert(
                m_origin_types.m_dynamic.m_type_instance ==
                immutable_type(node->m_check_value->m_LANG_determined_type.value()));

            m_ircontext.begin_eval_readonly_if_not_ignore(
                m_origin_types.m_dynamic.m_type_instance);

            WO_CONTINUE_PROCESS(node->m_check_value);
            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.apply_eval_result(
                [&](BytecodeGenerateContext::EvalResult& result)
                {
                    const woort_IRv2Value* const value_to_check = m_ircontext.take_eval_result();

                    result.deliver(m_ircontext,
                        m_ircontext.c().check(
                            value_to_check,
                            convert_lang_type_to_irv2(node->m_check_type->m_LANG_determined_type.value()).value()),
                        node->m_LANG_determined_type.value());
                });
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueTypeCast)
    {
        if (state == UNPROCESSED)
        {
            if (node->m_LANG_overload_call.has_value())
            {
                m_ircontext.eval_for_upper();
                WO_CONTINUE_PROCESS(node->m_LANG_overload_call.value());

                node->m_LANG_hold_state = AstValueMayConsiderOperatorOverload::IR_HOLD_FOR_OVERLOAD_CALL_EVAL;
                return HOLD;
            }
            else
            {
                auto* target_type_instance =
                    node->m_cast_type->m_LANG_determined_type.value();
                auto* target_determined_type_instance =
                    target_type_instance->get_determined_type().value();

                auto* src_type_instance =
                    node->m_cast_value->m_LANG_determined_type.value();
                auto* src_determined_type_instance =
                    src_type_instance->get_determined_type().value();

                if (target_determined_type_instance->m_base_type
                    == lang_TypeInstance::DeterminedType::VOID)
                {
                    // Here we need mark this sign to apply `eval_ignore`.
                    node->m_IR_need_eval = true;
                    m_ircontext.eval_and_ignore();
                }
                else if (src_determined_type_instance->m_base_type
                    == lang_TypeInstance::DeterminedType::NOTHING)
                {
                    node->m_IR_need_eval = false;

                    if (target_determined_type_instance->m_base_type
                        == lang_TypeInstance::DeterminedType::DYNAMIC)
                    {
                        m_ircontext.eval_for_upper_box();
                    }
                    else
                    {
                        m_ircontext.eval_for_upper_as_type(target_type_instance);
                    }
                }
                else if (
                    target_determined_type_instance->m_base_type
                        != src_determined_type_instance->m_base_type
                    && (
                        /* INT & HANDLE share the INT representation in WooRT. */
                        (target_determined_type_instance->m_base_type != lang_TypeInstance::DeterminedType::INTEGER
                            && target_determined_type_instance->m_base_type != lang_TypeInstance::DeterminedType::HANDLE)
                        || (src_determined_type_instance->m_base_type != lang_TypeInstance::DeterminedType::INTEGER
                            && src_determined_type_instance->m_base_type != lang_TypeInstance::DeterminedType::HANDLE)))
                {
                    if (target_determined_type_instance->m_base_type
                        != lang_TypeInstance::DeterminedType::DYNAMIC)
                    {
                        // Need runtime cast (or free BOOL -> INT conversion in IRv2).
                        node->m_IR_need_eval = true;

                        m_ircontext.begin_eval_readonly_if_not_ignore(src_type_instance);
                    }
                    else
                    {
                        // Need box.
                        node->m_IR_need_eval = false;

                        m_ircontext.eval_for_upper_box();
                    }
                }
                else
                {
                    // No cast
                    node->m_IR_need_eval = false;

                    m_ircontext.eval_for_upper();
                }

                // Eval.
                WO_CONTINUE_PROCESS(node->m_cast_value);

                return HOLD;
            } // close else block for non-overload path
        }
        else if (state == HOLD)
        {
            if (node->m_LANG_hold_state == AstValueMayConsiderOperatorOverload::IR_HOLD_FOR_OVERLOAD_CALL_EVAL)
            {
                wo_assert(node->m_LANG_overload_call.has_value());

                m_ircontext.cleanup_for_eval_upper();
            }
            else
            {
                if (node->m_IR_need_eval)
                {
                    m_ircontext.apply_eval_result(
                        [&](BytecodeGenerateContext::EvalResult& result)
                        {
                            auto* target_type_instance =
                                node->m_cast_type->m_LANG_determined_type.value();
                            auto* target_determined_type_instance =
                                target_type_instance->get_determined_type().value();

                            // The case where the target type is dynamic has already been handled by eval_for_upper_box;
                            // it is impossible for this situation to occur here.
                            wo_assert(target_determined_type_instance->m_base_type != lang_TypeInstance::DeterminedType::DYNAMIC);

                            // VOID or NOTHING expr needed, skip and give junk value.
                            const optional<woort_IRv2Type> target_ir_type =
                                convert_lang_type_to_irv2(target_type_instance);
                            if (!target_ir_type.has_value())
                            {
                                // VOID VALUE IS PURE JUNK VALUE.
                                result.deliver(m_ircontext, nullptr, node->m_LANG_determined_type.value());
                                return;
                            }

                            // Need runtime cast.
                            const woort_IRv2Value* const value_to_cast = m_ircontext.take_eval_result();

                            result.deliver(m_ircontext,
                                m_ircontext.c().cast(value_to_cast, target_ir_type.value()),
                                target_type_instance);
                        });
                }
                else
                    m_ircontext.cleanup_for_eval_upper();
            }
        }
        return WO_EXCEPT_ERROR(state, OKAY);

    }
    WO_PASS_PROCESSER(AstValueDoAsVoid)
    {
        if (state == UNPROCESSED)
        {
            // Cast to void, just ignore it.
            m_ircontext.eval_and_ignore();
            WO_CONTINUE_PROCESS(node->m_do_value);

            return HOLD;
        }
        else if (state == HOLD)
        {
            // VOID VALUE IS PURE JUNK VALUE.
            m_ircontext.apply_eval_result(
                [&](BytecodeGenerateContext::EvalResult& result)
                {
                    result.deliver(m_ircontext, nullptr, node->m_LANG_determined_type.value());
                });
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }

    WO_PASS_PROCESSER(AstFakeValueUnpack)
    {
        if (state == UNPROCESSED)
        {
            if (node->m_LANG_unpack_method == AstFakeValueUnpack::SHOULD_NOT_UNPACK)
            {
                lex.record_lang_error(lexer::msglevel_t::error, node,
                    diagnose::lang1::err_cannot_unpack_here{});

                return FAILED;
            }

            // The value is evaluated whatever the upper level wants: the consumer needs it.
            m_ircontext.begin_eval_readonly(node->m_unpack_value->m_LANG_determined_type.value());

            WO_CONTINUE_PROCESS(node->m_unpack_value);
            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.apply_eval_result(
                [&](BytecodeGenerateContext::EvalResult& result)
                {
                    IRCompiler& c = m_ircontext.c();
                    const woort_IRv2Value* const unpacked = m_ircontext.take_eval_result();

                    auto* const unpacking_type =
                        node->m_LANG_determined_type.value()->get_determined_type().value();

                    std::vector<const woort_IRv2Value*> values;

                    if (node->m_LANG_unpack_method == AstFakeValueUnpack::UNPACK_FOR_TUPLE)
                    {
                        // The fields are elements of the tuple literal being built.
                        wo_assert(unpacking_type->m_base_type == lang_TypeInstance::DeterminedType::TUPLE);

                        const auto& elem_types =
                            unpacking_type->m_external_type_description.m_tuple->m_element_types;

                        if (elem_types.size() <= UINT8_MAX)
                        {
                            vector<woort_IRv2SpreadFieldMode> field_modes(
                                elem_types.size(), WOORT_IRv2_SPREAD_FIELD_COPY);
                            values.push_back(c.spread_struct(unpacked, field_modes));
                        }
                        else
                        {
                            for (uint32_t i = 0; i < (uint32_t)elem_types.size(); ++i)
                            {
                                values.push_back(c.index_struct(
                                    unpacked, i, convert_lang_type_to_irv2_slot(elem_types[i])));
                            }
                        }
                    }
                    else
                    {
                        const auto& unpack_requirement = node->m_LANG_need_to_be_unpack_count.value();
                        const uint32_t required_count = (uint32_t)unpack_requirement.m_require_unpack_count;

                        if (unpacking_type->m_base_type == lang_TypeInstance::DeterminedType::TUPLE)
                        {
                            auto* tuple_info = unpacking_type->m_external_type_description.m_tuple;
                            const uint32_t tuple_elem_count = (uint32_t)tuple_info->m_element_types.size();

                            bool has_valueless_field = false;
                            for (lang_TypeInstance* const field_type : tuple_info->m_element_types)
                            {
                                if (!convert_lang_type_to_irv2(field_type).has_value())
                                {
                                    has_valueless_field = true;
                                    break;
                                }
                            }

                            if (!unpack_requirement.m_unpack_all
                                && tuple_elem_count <= UINT8_MAX
                                && !has_valueless_field)
                            {
                                // The whole tuple: what follows it is the rest of the arguments.
                                vector<woort_IRv2SpreadFieldMode> field_modes(
                                    tuple_elem_count, WOORT_IRv2_SPREAD_FIELD_COPY);

                                values.push_back(c.spread_struct(unpacked, field_modes));
                            }
                            else
                            {
                                // Variadic callee, large tuple, or tuple containing `nothing`/`void`
                                // fields whose target parameter expects another type.
                                for (uint32_t i = 0; i < tuple_elem_count; ++i)
                                {
                                    lang_TypeInstance* const field_type = tuple_info->m_element_types[i];
                                    const woort_IRv2Value* field = nullptr;

                                    if (!convert_lang_type_to_irv2(field_type).has_value())
                                    {
                                        const woort_IRv2Type target_ir_type =
                                            i < unpack_requirement.m_expected_param_types.size()
                                                ? convert_lang_type_to_irv2_slot(unpack_requirement.m_expected_param_types[i])
                                                : WOORT_IRv2_TYPE_DYN;

                                        field = c.never_read_value(target_ir_type);
                                    }
                                    else
                                    {
                                        field = c.index_struct(
                                            unpacked, i, convert_lang_type_to_irv2_slot(field_type));

                                        if (unpack_requirement.m_unpack_all && i >= required_count)
                                            field = c.box(field);
                                    }

                                    values.push_back(field);
                                }
                            }
                        }
                        else
                        {
                            // Type-checking already rejects a fill count above the
                            // spread limit, so this is an internal invariant now.
                            wo_assert(unpack_requirement.m_require_unpack_count <= UINT8_MAX);

                            // Elements of a vector are boxes: one of a primitive type
                            // has to be unboxed to be passed as such.
                            lang_TypeInstance* const element_type = unpacking_type
                                ->m_external_type_description.m_array_or_vector
                                ->m_element_type;

                            woort_BoxValueType _useless_type;
                            const bool element_needs_unboxing =
                                element_type->is_need_to_box_in_IR(&_useless_type);
                            (void)_useless_type;

                            if (unpack_requirement.m_unpack_all)
                            {
                                // All the elements: the rest is only known at run time.
                                values.push_back(c.spread_rest(
                                    unpacked, required_count, !element_needs_unboxing));
                            }
                            else if (required_count != 0)
                            {
                                values.push_back(c.spread(
                                    unpacked, required_count, !element_needs_unboxing));
                            }
                        }
                    }

                    result.deliver_values(m_ircontext, std::move(values));
                });
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueBinaryOperator)
    {
        if (state == UNPROCESSED)
        {
            // Clear stale IR state from prior compilation (REPL re-compile).
            node->m_IR_shortcut_variable_MUST_BE_CLEAR_FOR_REPL.reset();

            if (node->m_LANG_overload_call.has_value())
            {
                m_ircontext.eval_for_upper();
                WO_CONTINUE_PROCESS(node->m_LANG_overload_call.value());

                node->m_LANG_hold_state = AstValueBinaryOperator::IR_HOLD_FOR_OVERLOAD_CALL_EVAL;
            }
            else if (node->m_operator == AstValueBinaryOperator::LOGICAL_AND
                || node->m_operator == AstValueBinaryOperator::LOGICAL_OR)
            {
                // Need short cut: both operands write the same variable.
                if (!m_ircontext.is_eval_result_just_ignored())
                {
                    node->m_IR_shortcut_variable_MUST_BE_CLEAR_FOR_REPL.emplace(
                        m_ircontext.c().variable(WOORT_IRv2_TYPE_BOOL, nullptr));

                    m_ircontext.eval_to_assign(
                        lang_ValueInstance::Storage(node->m_IR_shortcut_variable_MUST_BE_CLEAR_FOR_REPL.value()),
                        m_origin_types.m_bool.m_type_instance,
                        std::nullopt);
                }
                else
                {
                    m_ircontext.begin_eval_readonly(m_origin_types.m_bool.m_type_instance);
                }

                WO_CONTINUE_PROCESS(node->m_left);

                node->m_LANG_hold_state = AstValueBinaryOperator::IR_HOLD_FOR_LAND_LOR_LEFT_SHORT_CUT;
            }
            else
            {
                lang_TypeInstance* const left_type = node->m_left->m_LANG_determined_type.value();
                lang_TypeInstance* const right_type = node->m_right->m_LANG_determined_type.value();
                lang_TypeInstance* const operand_type =
                    !convert_lang_type_to_irv2(left_type).has_value() ? right_type : left_type;

                m_ircontext.begin_eval_readonly_if_not_ignore(operand_type);
                WO_CONTINUE_PROCESS(node->m_right);

                m_ircontext.begin_eval_readonly_if_not_ignore(operand_type);
                WO_CONTINUE_PROCESS(node->m_left);

                node->m_LANG_hold_state = AstValueBinaryOperator::IR_HOLD_FOR_NORMAL_LR_EVAL;
            }
            return HOLD;
        }
        else if (state == HOLD)
        {
            switch (node->m_LANG_hold_state)
            {
            case AstValueBinaryOperator::IR_HOLD_FOR_LAND_LOR_LEFT_SHORT_CUT:
            {
                // The left operand's assignment: the variable holds the value
                // now. Without a variable (nobody reads the result) the value
                // itself is what was handed over.
                const woort_IRv2Value* left_result;

                if (node->m_IR_shortcut_variable_MUST_BE_CLEAR_FOR_REPL.has_value())
                {
                    m_ircontext.pop_eval_result();
                    left_result = m_ircontext.c().load_var(
                        node->m_IR_shortcut_variable_MUST_BE_CLEAR_FOR_REPL.value());
                }
                else
                    left_result = m_ircontext.take_eval_result();

                switch (node->m_operator)
                {
                case AstValueBinaryOperator::LOGICAL_AND:
                    m_ircontext.c().jccz(left_result, m_ircontext.c().named_label(node, "#lshortcut"));
                    break;
                case AstValueBinaryOperator::LOGICAL_OR:
                    m_ircontext.c().jcc(left_result, m_ircontext.c().named_label(node, "#lshortcut"));
                    break;
                default:
                    wo_error("Unknown operator.");
                    break;
                }

                // The right operand writes the same variable, or only runs when
                // nobody reads the result.
                if (node->m_IR_shortcut_variable_MUST_BE_CLEAR_FOR_REPL.has_value())
                {
                    m_ircontext.eval_to_assign(
                        lang_ValueInstance::Storage(node->m_IR_shortcut_variable_MUST_BE_CLEAR_FOR_REPL.value()),
                        m_origin_types.m_bool.m_type_instance,
                        std::nullopt);
                }
                else
                    m_ircontext.eval_and_ignore();

                WO_CONTINUE_PROCESS(node->m_right);

                node->m_LANG_hold_state = AstValueBinaryOperator::IR_HOLD_FOR_LAND_LOR_RIGHT;
                return HOLD;
            }
            case AstValueBinaryOperator::IR_HOLD_FOR_LAND_LOR_RIGHT:
            {
                m_ircontext.c().bind(m_ircontext.c().named_label(node, "#lshortcut"));

                m_ircontext.apply_eval_result(
                    [&](BytecodeGenerateContext::EvalResult& result)
                    {
                        // The right operand's assignment: the variable holds the value.
                        m_ircontext.pop_eval_result();

                        result.deliver(
                            m_ircontext,
                            m_ircontext.c().load_var(node->m_IR_shortcut_variable_MUST_BE_CLEAR_FOR_REPL.value()),
                            node->m_LANG_determined_type.value());
                    }
                );
                break;
            }
            case AstValueBinaryOperator::IR_HOLD_FOR_NORMAL_LR_EVAL:
                wo_assert(!node->m_LANG_overload_call.has_value());

                m_ircontext.apply_eval_result(
                    [&](BytecodeGenerateContext::EvalResult& result)
                    {
                        // The left operand was evaluated first: it is the further one down.
                        const woort_IRv2Value* const right_value = m_ircontext.take_eval_result();
                        const woort_IRv2Value* const left_value = m_ircontext.take_eval_result();

                        IRCompiler& c = m_ircontext.c();

                        wo_assert(woort_IRv2_type_of(left_value) == woort_IRv2_type_of(right_value));

                        const woort_IRv2Value* value = nullptr;
                        switch (node->m_operator)
                        {
                        case AstValueBinaryOperator::ADD:
                            value = c.add(left_value, right_value);
                            break;
                        case AstValueBinaryOperator::SUBSTRACT:
                            value = c.sub(left_value, right_value);
                            break;
                        case AstValueBinaryOperator::MULTIPLY:
                            value = c.mul(left_value, right_value);
                            break;
                        case AstValueBinaryOperator::DIVIDE:
                            value = c.div(left_value, right_value);
                            break;
                        case AstValueBinaryOperator::MODULO:
                            value = c.mod(left_value, right_value);
                            break;
                        case AstValueBinaryOperator::GREATER:
                        case AstValueBinaryOperator::GREATER_EQUAL:
                        case AstValueBinaryOperator::LESS:
                        case AstValueBinaryOperator::LESS_EQUAL:
                        case AstValueBinaryOperator::EQUAL:
                        case AstValueBinaryOperator::NOT_EQUAL:
                            value = c.cmp(comparison_predicate(node->m_operator), left_value, right_value);
                            break;
                        default:
                            wo_error("Unknown operator.");
                            break;
                        }

                        result.deliver(m_ircontext, value, node->m_LANG_determined_type.value());
                    });

                break;
            case AstValueBinaryOperator::IR_HOLD_FOR_OVERLOAD_CALL_EVAL:
                wo_assert(node->m_LANG_overload_call.has_value());

                m_ircontext.cleanup_for_eval_upper();
                break;
            default:
                wo_error("Unknown hold state.");
                break;
            }
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueUnaryOperator)
    {
        if (state == UNPROCESSED)
        {
            lang_TypeInstance* const expect_type =
                node->m_operator == AstValueUnaryOperator::LOGICAL_NOT
                    ? m_origin_types.m_bool.m_type_instance
                    : node->m_LANG_determined_type.value();

            m_ircontext.begin_eval_readonly_if_not_ignore(expect_type);
            WO_CONTINUE_PROCESS(node->m_operand);
            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.apply_eval_result(
                [&](BytecodeGenerateContext::EvalResult& result)
                {
                    const woort_IRv2Value* const operand = m_ircontext.take_eval_result();

                    const woort_IRv2Value* value = nullptr;
                    switch (node->m_operator)
                    {
                    case AstValueUnaryOperator::NEGATIVE:
                        wo_assert(woort_IRv2_type_of(operand) == WOORT_IRv2_TYPE_INT
                            || woort_IRv2_type_of(operand) == WOORT_IRv2_TYPE_REAL);
                        value = m_ircontext.c().neg(operand);
                        break;
                    case AstValueUnaryOperator::LOGICAL_NOT:
                        wo_assert(woort_IRv2_type_of(operand) == WOORT_IRv2_TYPE_BOOL);
                        value = m_ircontext.c().not_(operand);
                        break;
                    default:
                        wo_error("Unknown operator.");
                        break;
                    }

                    result.deliver(m_ircontext, value, node->m_LANG_determined_type.value());
                }
            );
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    /*
        Pushes the request a branch of a conditional expression (?:) is evaluated
        under. Both branches hand their value over the same way:
          the upper level assigns it   both branches write the target of the upper level;
          nobody reads it              the branch runs for its side effects only;
          otherwise                    both branches write a variable, read once the branches meet.
    */
    static lang_TypeInstance* trible_branch_result_type(
        LangContext& lang, ast::AstValueTribleOperator* node)
    {
        const BytecodeGenerateContext::EvalResult& top =
            lang.m_ircontext.current_eval_request();

        if (convert_lang_type_to_irv2(node->m_LANG_determined_type.value()).has_value())
            return node->m_LANG_determined_type.value();

        if (top.m_treat_as_type.has_value())
            return top.m_treat_as_type.value();

        if (top.m_boxed)
            return lang.m_origin_types.m_dynamic.m_type_instance;

        return node->m_LANG_determined_type.value();
    }

    static void begin_value_branch(LangContext& lang, ast::AstValueTribleOperator* node)
    {
        BytecodeGenerateContext& ctx = lang.m_ircontext;

        if (ctx.upper_need_assign())
        {
            ctx.eval_for_upper();
            return;
        }

        if (ctx.is_eval_result_just_ignored())
        {
            ctx.eval_and_ignore();
            return;
        }

        lang_TypeInstance* const branch_type = trible_branch_result_type(lang, node);

        if (!node->m_IR_result_variable_MUST_BE_CLEAR_FOR_REPL.has_value())
        {
            node->m_IR_result_variable_MUST_BE_CLEAR_FOR_REPL.emplace(
                ctx.c().variable(convert_lang_type_to_irv2_slot(branch_type), nullptr));
        }

        ctx.eval_to_assign(
            lang_ValueInstance::Storage(node->m_IR_result_variable_MUST_BE_CLEAR_FOR_REPL.value()),
            branch_type,
            std::nullopt);
    }

    WO_PASS_PROCESSER(AstValueTribleOperator)
    {
        if (state == UNPROCESSED)
        {
            // Clear stale IR state from prior compilation (REPL re-compile).
            node->m_IR_result_variable_MUST_BE_CLEAR_FOR_REPL.reset();

            if (node->m_condition->m_evaled_const_value.has_value())
            {
                m_ircontext.eval_for_upper_as_type(node->m_LANG_determined_type.value());

                if (node->m_condition->m_evaled_const_value.value().value_bool() != 0)
                    WO_CONTINUE_PROCESS(node->m_true_value);
                else
                    WO_CONTINUE_PROCESS(node->m_false_value);

                node->m_LANG_hold_state = AstValueTribleOperator::IR_HOLD_FOR_BRANCH_CONST_EVAL;
            }
            else
            {
                auto binop_may_null = try_get_optimizable_comparison_binop(node->m_condition);
                if (binop_may_null.has_value())
                {
                    auto* binop = binop_may_null.value();
                    m_ircontext.begin_eval_readonly(binop->m_left->m_LANG_determined_type.value());
                    if (!pass_final_value(lex, binop->m_left))
                        return FAILED;
                    auto* left_val = m_ircontext.take_eval_result();

                    m_ircontext.begin_eval_readonly(binop->m_right->m_LANG_determined_type.value());
                    if (!pass_final_value(lex, binop->m_right))
                        return FAILED;
                    auto* right_val = m_ircontext.take_eval_result();

                    emit_optimized_jcc_negated(m_ircontext.c(), binop, left_val, right_val,
                        m_ircontext.c().named_label(node, "#cond_false"));
                }
                else
                {
                    m_ircontext.begin_eval_readonly(m_origin_types.m_bool.m_type_instance);
                    WO_CONTINUE_PROCESS(node->m_condition);

                    node->m_LANG_hold_state = AstValueTribleOperator::IR_HOLD_FOR_COND_EVAL;
                    return HOLD;
                }

                begin_value_branch(*this, node);
                WO_CONTINUE_PROCESS(node->m_true_value);

                node->m_LANG_hold_state = AstValueTribleOperator::IR_HOLD_FOR_BRANCH_A_EVAL;
            }
            return HOLD;
        }
        else if (state == HOLD)
        {
            switch (node->m_LANG_hold_state)
            {
            case AstValueTribleOperator::IR_HOLD_FOR_COND_EVAL:
            {
                const woort_IRv2Value* const cond = m_ircontext.take_eval_result();
                m_ircontext.c().jccz(cond, m_ircontext.c().named_label(node, "#cond_false"));

                begin_value_branch(*this, node);
                WO_CONTINUE_PROCESS(node->m_true_value);

                node->m_LANG_hold_state = AstValueTribleOperator::IR_HOLD_FOR_BRANCH_A_EVAL;
                return HOLD;
            }
            case AstValueTribleOperator::IR_HOLD_FOR_BRANCH_A_EVAL:
            {
                m_ircontext.c().jmp(m_ircontext.c().named_label(node, "#cond_end"));
                m_ircontext.c().bind(m_ircontext.c().named_label(node, "#cond_false"));

                if (!m_ircontext.is_eval_result_just_ignored())
                {
                    // The true branch's assignment, to the variable or to the target
                    // of the upper level: the value is there now.
                    m_ircontext.pop_eval_result();
                }

                // The false branch hands its value over the same way.
                begin_value_branch(*this, node);

                WO_CONTINUE_PROCESS(node->m_false_value);

                node->m_LANG_hold_state = AstValueTribleOperator::IR_HOLD_FOR_BRANCH_B_EVAL;
                return HOLD;
            }
            case AstValueTribleOperator::IR_HOLD_FOR_BRANCH_B_EVAL:
            {
                m_ircontext.c().bind(m_ircontext.c().named_label(node, "#cond_end"));

                if (node->m_IR_result_variable_MUST_BE_CLEAR_FOR_REPL.has_value())
                {
                    m_ircontext.apply_eval_result(
                        [&](BytecodeGenerateContext::EvalResult& result)
                        {
                            // The false branch's assignment: the variable holds the value.
                            m_ircontext.pop_eval_result();

                            result.deliver(
                                m_ircontext,
                                m_ircontext.c().load_var(node->m_IR_result_variable_MUST_BE_CLEAR_FOR_REPL.value()),
                                trible_branch_result_type(*this, node));
                        }
                    );
                }
                else
                {
                    if (!m_ircontext.is_eval_result_just_ignored())
                    {
                        // The false branch's assignment to the target of the upper
                        // level: the value is there now.
                        m_ircontext.pop_eval_result();
                    }

                    // The branches wrote the target of the upper level themselves, or
                    // nobody wants a value: the request is consumed, that is all.
                    m_ircontext.apply_eval_result(
                        [&](BytecodeGenerateContext::EvalResult&) noexcept {});
                }
                break;
            }
            case AstValueTribleOperator::IR_HOLD_FOR_BRANCH_CONST_EVAL:
                m_ircontext.cleanup_for_eval_upper();
                break;
            default:
                wo_error("Unknown hold state.");
                break;
            }
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueIndex)
    {
        if (state == UNPROCESSED)
        {
            if (node->m_LANG_overload_call.has_value())
            {
                m_ircontext.eval_for_upper();
                WO_CONTINUE_PROCESS(node->m_LANG_overload_call.value());

                node->m_LANG_hold_state = AstValueIndex::IR_HOLD_FOR_OVERLOAD_CALL_EVAL;
            }
            else
            {
                // The container, then the index, in the order written.
                if (!node->m_LANG_fast_index_for_struct.has_value())
                {
                    auto* const container_dt = node->m_container->m_LANG_determined_type.value()
                        ->get_determined_type().value();
                    lang_TypeInstance* const index_expect_type =
                        (container_dt->m_base_type == lang_TypeInstance::DeterminedType::DICTIONARY
                            || container_dt->m_base_type == lang_TypeInstance::DeterminedType::MAPPING)
                            ? container_dt->m_external_type_description.m_dictionary_or_mapping->m_key_type
                            : m_origin_types.m_int.m_type_instance;

                    m_ircontext.begin_eval_readonly_if_not_ignore(index_expect_type);
                    WO_CONTINUE_PROCESS(node->m_index);
                }

                m_ircontext.begin_eval_readonly_if_not_ignore(
                    node->m_container->m_LANG_determined_type.value());
                WO_CONTINUE_PROCESS(node->m_container);

                node->m_LANG_hold_state = AstValueIndex::IR_HOLD_FOR_NORMAL_LR_EVAL;
            }

            return HOLD;
        }
        else if (state == HOLD)
        {
            switch (node->m_LANG_hold_state)
            {
            case AstValueIndex::IR_HOLD_FOR_OVERLOAD_CALL_EVAL:
                wo_assert(node->m_LANG_overload_call.has_value());
                m_ircontext.cleanup_for_eval_upper();
                break;
            case AstValueIndex::IR_HOLD_FOR_NORMAL_LR_EVAL:
                wo_assert(!node->m_LANG_overload_call.has_value());

                m_ircontext.apply_eval_result(
                    [&](BytecodeGenerateContext::EvalResult& result)
                    {
                        IRCompiler& c = m_ircontext.c();

                        // The container was evaluated first, so the index is on top.
                        const woort_IRv2Value* index_value = nullptr;
                        if (!node->m_LANG_fast_index_for_struct.has_value())
                            index_value = m_ircontext.take_eval_result();

                        const woort_IRv2Value* const container_value = m_ircontext.take_eval_result();
                        const woort_IRv2Type value_type =
                            convert_lang_type_to_irv2_slot(node->m_LANG_determined_type.value());

                        const auto container_base =
                            node->m_container->m_LANG_determined_type.value()
                                ->get_determined_type().value()->m_base_type;

                        const woort_IRv2Value* indexed_value = nullptr;
                        switch (container_base)
                        {
                        case lang_TypeInstance::DeterminedType::ARRAY:
                        case lang_TypeInstance::DeterminedType::VECTOR:
                            indexed_value = c.index_vec(container_value, index_value, value_type);
                            break;
                        case lang_TypeInstance::DeterminedType::DICTIONARY:
                        case lang_TypeInstance::DeterminedType::MAPPING:
                            indexed_value = c.index_map(container_value, index_value, value_type);
                            break;
                        case lang_TypeInstance::DeterminedType::STRING:
                            indexed_value = c.index_string(container_value, index_value);
                            break;
                        case lang_TypeInstance::DeterminedType::TUPLE:
                        case lang_TypeInstance::DeterminedType::STRUCT:
                            indexed_value = c.index_struct(
                                container_value,
                                (uint32_t)node->m_LANG_fast_index_for_struct.value(),
                                value_type);
                            break;
                        default:
                            wo_error("Unknown container type.");
                            break;
                        }

                        result.deliver(m_ircontext,
                            convert_lang_type_to_irv2(node->m_LANG_determined_type.value()).has_value()
                                ? indexed_value
                                : nullptr,
                            node->m_LANG_determined_type.value());
                    }
                );
                break;
            default:
                wo_error("Unknown type.");
            }

        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueStruct)
    {
        if (state == UNPROCESSED)
        {
            lang_TypeInstance::DeterminedType::Struct* struct_detail_info = nullptr;
            if (node->m_marked_struct_type.has_value())
            {
                struct_detail_info = node->m_marked_struct_type.value()->m_LANG_determined_type.value()
                    ->get_determined_type().value()->m_external_type_description.m_struct;
            }

            // The values in the order written, be the struct of a declared type or
            // an anonymous one. The process stack runs the last pushed first.
            for (auto rit_field = node->m_fields.rbegin(); rit_field != node->m_fields.rend(); ++rit_field)
            {
                lang_TypeInstance* const expect_type = struct_detail_info != nullptr
                    ? struct_detail_info->m_member_types.at((*rit_field)->m_name).m_member_type
                    : (*rit_field)->m_value->m_LANG_determined_type.value();

                m_ircontext.begin_eval_readonly_if_not_ignore(expect_type);
                WO_CONTINUE_PROCESS((*rit_field)->m_value);
            }
            return HOLD;
        }
        else if (state == HOLD)
        {
            m_ircontext.apply_eval_result(
                [&](BytecodeGenerateContext::EvalResult& result)
                {
                    // The values arrive in the order they were evaluated, which is the
                    // order written.
                    std::vector<const woort_IRv2Value*> values;
                    take_eval_values(m_ircontext, node->m_fields.size(), values);

                    if (node->m_marked_struct_type.has_value())
                    {
                        // The struct of a declared type is built in the order of its members.
                        auto* const struct_detail_info = node->m_marked_struct_type.value()
                            ->m_LANG_determined_type.value()
                            ->get_determined_type().value()
                            ->m_external_type_description.m_struct;

                        std::vector<const woort_IRv2Value*> members(values.size());
                        for (size_t i = 0; i < node->m_fields.size(); ++i)
                        {
                            members[(size_t)struct_detail_info
                                ->m_member_types.at(node->m_fields[i]->m_name).m_offset] = values[i];
                        }
                        values = std::move(members);
                    }

                    result.deliver(m_ircontext,
                        m_ircontext.c().mk_struct(values),
                        node->m_LANG_determined_type.value());
                }
            );
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueMakeUnion)
    {
        if (state == UNPROCESSED)
        {
            if (node->m_packed_value.has_value())
            {
                m_ircontext.begin_eval_readonly_if_not_ignore(
                    node->m_packed_value.value()->m_LANG_determined_type.value());

                WO_CONTINUE_PROCESS(node->m_packed_value.value());
            }
            return HOLD;
        }
        else
        {
            m_ircontext.apply_eval_result(
                [&](BytecodeGenerateContext::EvalResult& result)
                {
                    const bool has_mkunion_value = node->m_packed_value.has_value();

                    // What the item handed over is taken even when it is void:
                    // a void item is no item, nil is the packing value.
                    const woort_IRv2Value* const mkunion_value =
                        has_mkunion_value ? m_ircontext.take_eval_result()
                                          : m_ircontext.c().const_nil();

                    result.deliver(m_ircontext,
                        m_ircontext.c().mk_union(mkunion_value, (uint32_t)node->m_index),
                        node->m_LANG_determined_type.value());
                }
            );
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
    WO_PASS_PROCESSER(AstValueVariadicArgumentsPack)
    {
        wo_assert(state == UNPROCESSED);
        m_ircontext.apply_eval_result(
            [&](BytecodeGenerateContext::EvalResult& result)
            {
                // Everything beyond the declared parameters, as a vector.
                result.deliver(m_ircontext, m_ircontext.c().pack_args(), node->m_LANG_determined_type.value());
            }
        );
        return OKAY;
    }
    WO_PASS_PROCESSER(AstValueIROpnum)
    {
        // A value the generator computed earlier, in place of an expression that must not be evaluated twice.
        wo_assert(state == UNPROCESSED);
        m_ircontext.apply_eval_result(
            [&](BytecodeGenerateContext::EvalResult& result)
            {
                result.deliver(m_ircontext, node->m_opnum, node->m_LANG_determined_type.value());
            }
        );
        return OKAY;
    }
    // current <operation>= right, for the assignment operators that are not overloaded.
    static const woort_IRv2Value* apply_assign_operation(
        IRCompiler& c,
        ast::AstValueAssign::assign_type assign_type,
        const woort_IRv2Value* current,
        const woort_IRv2Value* right)
    {
        switch (assign_type)
        {
        case ast::AstValueAssign::ADD_ASSIGN:
            return c.add(current, right);
        case ast::AstValueAssign::SUBSTRACT_ASSIGN:
            return c.sub(current, right);
        case ast::AstValueAssign::MULTIPLY_ASSIGN:
            return c.mul(current, right);
        case ast::AstValueAssign::DIVIDE_ASSIGN:
            return c.div(current, right);
        case ast::AstValueAssign::MODULO_ASSIGN:
            return c.mod(current, right);
        default:
            wo_error("Unknown operator.");
            return nullptr;
        }
    }

    WO_PASS_PROCESSER(AstValueAssign)
    {
        // Variable:
        //      V = E               V/E
        //      V += E              V/tmp
        //      V = op+ V E         cr
        // Index:
        //      C[I] = E            E
        //      C[I] += E           tmp
        //      C[I] = op+ C[I] E   cr

        if (state == UNPROCESSED)
        {
            if (node->m_assign_place->node_type == AstBase::AST_PATTERN_VARIABLE)
            {
                AstPatternVariable* assign_var = static_cast<AstPatternVariable*>(node->m_assign_place);
                lang_ValueInstance* assign_value_instance = assign_var->m_variable->m_LANG_variable_instance.value();

                if (!assign_value_instance->m_IR_storage.has_value())
                {
                    lex.record_lang_error(lexer::msglevel_t::error, node,
                        diagnose::lang2::err_variable_storage_not_determined{assign_value_instance});

                    if (assign_value_instance->m_symbol->m_symbol_declare_ast.has_value())
                        lex.record_lang_error(lexer::msglevel_t::infom,
                            assign_value_instance->m_symbol->m_symbol_declare_ast.value(),
                            diagnose::lang1::info_symbol_named_defined_here{get_value_name(assign_value_instance)});

                    return FAILED;
                }

                const lang_ValueInstance::Storage& storage = assign_value_instance->m_IR_storage.value();
                lang_TypeInstance* const assign_type = assign_var->m_variable->m_LANG_determined_type.value();

                switch (node->m_assign_type)
                {
                case AstValueAssign::ASSIGN:
                    m_ircontext.eval_to_assign(storage, assign_type, node);
                    WO_CONTINUE_PROCESS(node->m_right);
                    break;
                default:
                    if (node->m_LANG_overload_call.has_value())
                    {
                        // WTF! WTF! WTF!
                        // IT'S FXXKING FUNCTION OVERLOAD CALL!

                        // We just eval it and assigned it to value.
                        m_ircontext.eval_to_assign(storage, assign_type, node);
                        WO_CONTINUE_PROCESS(node->m_LANG_overload_call.value());
                    }
                    else
                    {
                        m_ircontext.begin_eval_readonly(assign_type);
                        WO_CONTINUE_PROCESS(node->m_right);
                    }
                    break;
                }

                node->m_LANG_hold_state = AstValueAssign::IR_HOLD_TO_APPLY_ASSIGN;
            }
            else
            {
                wo_assert(node->m_assign_place->node_type == AstBase::AST_PATTERN_INDEX);
                AstPatternIndex* pattern_index = static_cast<AstPatternIndex*>(node->m_assign_place);
                // What ever, we need eval container and index for following operation;

                node->m_LANG_hold_state = AstValueAssign::IR_HOLD_FOR_INDEX_PATTERN_EVAL;

                switch (node->m_assign_type)
                {
                case AstValueAssign::ASSIGN:
                    // Container, index, value: in the order written.
                    node->m_LANG_hold_state = AstValueAssign::IR_HOLD_TO_APPLY_ASSIGN;
                    m_ircontext.begin_eval_readonly(pattern_index->m_index->m_LANG_determined_type.value());
                    WO_CONTINUE_PROCESS(node->m_right);

                    /* FALL THROUGH */
                    [[fallthrough]];
                default:
                    if (!pattern_index->m_index->m_LANG_fast_index_for_struct.has_value())
                    {
                        auto* const container_dt = pattern_index->m_index->m_container
                            ->m_LANG_determined_type.value()->get_determined_type().value();
                        lang_TypeInstance* const index_expect_type =
                            (container_dt->m_base_type == lang_TypeInstance::DeterminedType::DICTIONARY
                                || container_dt->m_base_type == lang_TypeInstance::DeterminedType::MAPPING)
                                ? container_dt->m_external_type_description.m_dictionary_or_mapping->m_key_type
                                : m_origin_types.m_int.m_type_instance;

                        m_ircontext.begin_eval_readonly(index_expect_type);
                        WO_CONTINUE_PROCESS(pattern_index->m_index->m_index);
                    }

                    m_ircontext.begin_eval_readonly(
                        pattern_index->m_index->m_container->m_LANG_determined_type.value());
                    WO_CONTINUE_PROCESS(pattern_index->m_index->m_container);
                    break;
                }
            }
            return HOLD;
        }
        else if (state == HOLD)
        {
            switch (node->m_LANG_hold_state)
            {
            case AstValueAssign::IR_HOLD_FOR_INDEX_PATTERN_EVAL:
            {
                AstPatternIndex* pattern_index = static_cast<AstPatternIndex*>(node->m_assign_place);

                wo_assert(node->m_assign_type != AstValueAssign::ASSIGN
                    && node->m_assign_place->node_type == AstBase::AST_PATTERN_INDEX);

                wo_assert(!node->m_LANG_overload_call.has_value()
                    || node->m_LANG_overload_call.value()->m_arguments.front() == pattern_index->m_index);

                // ATTENTION: The overload call evaluates the index expression again:
                //  put the values that are already computed in place of the expressions.
                // The index was evaluated last: it is on top.
                if (!pattern_index->m_index->m_LANG_fast_index_for_struct.has_value())
                {
                    AstValueIROpnum* const index_holder = new AstValueIROpnum(m_ircontext.take_eval_result());
                    index_holder->m_LANG_determined_type = pattern_index->m_index->m_index->m_LANG_determined_type;
                    index_holder->source_location = pattern_index->m_index->m_index->source_location;
                    pattern_index->m_index->m_index = index_holder;
                }

                AstValueIROpnum* const container_holder = new AstValueIROpnum(m_ircontext.take_eval_result());
                container_holder->m_LANG_determined_type = pattern_index->m_index->m_container->m_LANG_determined_type;
                container_holder->source_location = pattern_index->m_index->m_container->source_location;
                pattern_index->m_index->m_container = container_holder;

                if (node->m_LANG_overload_call.has_value())
                {
                    m_ircontext.begin_eval_readonly(
                        node->m_LANG_overload_call.value()->m_LANG_determined_type.value());
                    WO_CONTINUE_PROCESS(node->m_LANG_overload_call.value());
                }
                else
                {
                    // The right side, then the element is read through the index
                    // node holding the nodes put in place of the expressions.
                    m_ircontext.begin_eval_readonly(pattern_index->m_index->m_LANG_determined_type.value());
                    WO_CONTINUE_PROCESS(node->m_right);

                    m_ircontext.begin_eval_readonly(pattern_index->m_index->m_LANG_determined_type.value());
                    WO_CONTINUE_PROCESS(pattern_index->m_index);
                }

                node->m_LANG_hold_state = AstValueAssign::IR_HOLD_TO_APPLY_ASSIGN;
                return HOLD;
            }
            case AstValueAssign::IR_HOLD_TO_APPLY_ASSIGN:
            {
                // What the assignment evaluates to; null when it does not.
                const woort_IRv2Value* eval_result_for_upper = nullptr;
                IRCompiler& c = m_ircontext.c();

                if (node->m_assign_place->node_type == AstBase::AST_PATTERN_VARIABLE)
                {
                    AstPatternVariable* assign_var = static_cast<AstPatternVariable*>(node->m_assign_place);
                    lang_ValueInstance* assign_value_instance = assign_var->m_variable->m_LANG_variable_instance.value();

                    const lang_ValueInstance::Storage& storage = assign_value_instance->m_IR_storage.value();
                    lang_TypeInstance* const assign_type = assign_var->m_variable->m_LANG_determined_type.value();

                    if (node->m_assign_type == AstValueAssign::ASSIGN
                        || node->m_LANG_overload_call.has_value())
                    {
                        // The right side stored its value itself; what it handed
                        // over is read even when nobody uses it.
                        eval_result_for_upper = m_ircontext.take_eval_result();
                    }
                    else
                    {
                        // Do normal assign operate;
                        const woort_IRv2Value* const right_value_result = m_ircontext.take_eval_result();

                        const woort_IRv2Value* const current_value =
                            m_ircontext.load_storage(storage, assign_type);

                        eval_result_for_upper = apply_assign_operation(
                            c, node->m_assign_type, current_value, right_value_result);

                        // Write back.
                        m_ircontext.store_storage(storage, eval_result_for_upper);
                    }
                }
                else
                {
                    AstPatternIndex* pattern_index = static_cast<AstPatternIndex*>(node->m_assign_place);

                    lang_TypeInstance* const assign_type_instance =
                        pattern_index->m_index->m_LANG_determined_type.value();

                    auto* const determined_container_type =
                        pattern_index->m_index->m_container->m_LANG_determined_type.value()
                            ->get_determined_type().value();

                    const woort_IRv2Value* container_value;
                    const woort_IRv2Value* index_value = nullptr;

                    if (node->m_assign_type == AstValueAssign::ASSIGN)
                    {
                        // Container, index, value: the value is the last one, on top.
                        eval_result_for_upper = m_ircontext.take_eval_result();

                        if (!pattern_index->m_index->m_LANG_fast_index_for_struct.has_value())
                            index_value = m_ircontext.take_eval_result();

                        container_value = m_ircontext.take_eval_result();
                    }
                    else
                    {
                        // The container and the index were evaluated before the
                        // rest, as nodes holding the values in place of the expressions.
                        container_value = static_cast<AstValueIROpnum*>(
                            pattern_index->m_index->m_container)->m_opnum;

                        if (!pattern_index->m_index->m_LANG_fast_index_for_struct.has_value())
                            index_value = static_cast<AstValueIROpnum*>(
                                pattern_index->m_index->m_index)->m_opnum;
                    }

                    if (node->m_assign_type != AstValueAssign::ASSIGN)
                    {
                        if (node->m_LANG_overload_call.has_value())
                            eval_result_for_upper = m_ircontext.take_eval_result();
                        else
                        {
                            // The right side, then the current element, which is on top.
                            const woort_IRv2Value* const right_value_result = m_ircontext.take_eval_result();
                            const woort_IRv2Value* const current_value = m_ircontext.take_eval_result();

                            eval_result_for_upper = apply_assign_operation(
                                c, node->m_assign_type, current_value, right_value_result);
                        }
                    }

                    /////////////////////// EVAL FINISHED ///////////////////////

                    switch (determined_container_type->m_base_type)
                    {
                    case lang_TypeInstance::DeterminedType::ARRAY:
                    case lang_TypeInstance::DeterminedType::VECTOR:
                        // NOTE: index_value must be valid, check m_LANG_fast_index_for_struct to make sure it.
                        //  if m_LANG_fast_index_for_struct should be nullopt here.
                        c.set_vec(container_value, index_value, eval_result_for_upper);
                        break;

                    case lang_TypeInstance::DeterminedType::DICTIONARY:
                        // The key has to exist.
                        c.set_map(container_value, index_value, eval_result_for_upper);
                        break;

                    case lang_TypeInstance::DeterminedType::MAPPING:
                        // A missing key is inserted.
                        c.set_or_insert_map(container_value, index_value, eval_result_for_upper);
                        break;

                    case lang_TypeInstance::DeterminedType::STRUCT:
                    case lang_TypeInstance::DeterminedType::TUPLE:
                        c.set_struct(
                            container_value,
                            (uint32_t)pattern_index->m_index->m_LANG_fast_index_for_struct.value(),
                            eval_result_for_upper);
                        break;

                    default:
                        wo_error("Unknown type.");
                        break;
                    }
                }

                m_ircontext.apply_eval_result(
                    [&](BytecodeGenerateContext::EvalResult& result)
                    {
                        if (node->m_valued_assign)
                        {
                            result.deliver(
                                m_ircontext,
                                convert_lang_type_to_irv2(node->m_LANG_determined_type.value()).has_value()
                                    ? eval_result_for_upper
                                    : nullptr,
                                node->m_LANG_determined_type.value());
                        }
                        else
                            // No valued return, junk it: give a junk value.
                            result.deliver(m_ircontext, nullptr, node->m_LANG_determined_type.value());
                    }
                );
                break;
            }
            default:
                wo_error("Unknown hold state.");
                break;
            }
        }
        return WO_EXCEPT_ERROR(state, OKAY);
    }
#undef WO_PASS_PROCESSER

    bool LangContext::codegen_template_value_instance_if_needed(
        lexer& lex, lang_TemplateAstEvalStateValue* template_instance)
    {
        wo_assert(template_instance->m_state == lang_TemplateAstEvalStateValue::state::EVALUATED);

        lang_ValueInstance* template_value_instance = template_instance->m_value_instance.get();

        // Already handled by the passir pattern handler (pattern AST was in
        // the current eval's tree). Nothing to do.
        if (template_value_instance->m_IR_storage.has_value())
            return true;

        // Skip instances whose function template arguments are still
        // unfinished (mirrors the pattern handler logic).
        if (template_instance->m_constant_template_argument_have_unfinished_function)
        {
            for (auto& argument : template_value_instance->m_instance_template_arguments.value())
            {
                if (!argument.m_constant.has_value())
                    continue;

                auto constant = argument.m_constant.value().value_try_function();
                if (!constant.has_value())
                    continue;

                auto& captured_context = constant.value()->m_LANG_captured_context;
                if (!captured_context.m_finished
                    || !captured_context.m_captured_variables.empty())
                    return true; // Skip bad instance.
            }
        }

        if (!template_value_instance->IR_need_storage())
        {
            // No need storage — function value, just let the compiler see it.
            auto function = template_value_instance->m_determined_constant_or_function
                .value().value_try_function();

            if (function.has_value())
            {
                m_ircontext.eval_and_ignore();
                if (!pass_final_value(lex, function.value()))
                    return false;
            }
            return true;
        }

        const bool pvalue_boxing = begin_variable_init(
            template_value_instance,
            static_cast<ast::AstBase*>(template_instance->m_ast));

        if (!pass_final_value(lex, static_cast<AstValueBase*>(template_instance->m_ast)))
            return false;

        end_variable_init(template_value_instance, pvalue_boxing);

        return true;
    }

    bool LangContext::pass_final_value(lexer& lex, AstValueBase* val)
    {
        bool anylize_result =
            anylize_pass(lex, val, &LangContext::pass_final_B_process_bytecode_generation, true);

        return anylize_result;
    }
    LangContext::pass_behavior LangContext::pass_final_A_process_bytecode_generation(
        lexer& lex, const AstNodeWithState& node_state, PassProcessStackT& out_stack)
    {
        if (node_state.m_ast_node->node_type >= AstBase::AST_VALUE_begin
            && node_state.m_ast_node->node_type < AstBase::AST_VALUE_end)
        {
            // Is value, goto final pass B.
            wo_assert(node_state.m_state == UNPROCESSED);

            AstValueBase* eval_value = static_cast<AstValueBase*>(node_state.m_ast_node);
            lang_TypeInstance* type_instance = eval_value->m_LANG_determined_type.value();

            if (type_instance->m_symbol != m_origin_types.m_void.m_symbol
                && type_instance->m_symbol != m_origin_types.m_nothing.m_symbol)
            {
                lex.record_lang_error(lexer::msglevel_t::error, eval_value,
                    diagnose::lang2::err_non_void_type_expr_as_stmt{type_instance});

                return FAILED;
            }

            m_ircontext.eval_and_ignore();
            bool result = pass_final_value(lex, eval_value);

            if (result)
                return OKAY;
            else
                return FAILED;
        }
        wo_assert(node_state.m_ast_node->node_type == AstBase::AST_EMPTY
            || m_passir_A_processers->check_has_processer(node_state.m_ast_node->node_type));

        return m_passir_A_processers->process_node(this, lex, node_state, out_stack);
    }
    LangContext::pass_behavior LangContext::pass_final_B_process_bytecode_generation(
        lexer& lex, const AstNodeWithState& node_state, PassProcessStackT& out_stack)
    {
        // PASS1 must process all nodes.
        wo_assert(node_state.m_ast_node->node_type == AstBase::AST_EMPTY
            || m_passir_B_processers->check_has_processer(node_state.m_ast_node->node_type));
        wo_assert(node_state.m_ast_node->node_type >= AstBase::AST_VALUE_begin
            && node_state.m_ast_node->node_type < AstBase::AST_VALUE_end);

        AstValueBase* ast_value = static_cast<AstValueBase*>(node_state.m_ast_node);
        if (ast_value->m_evaled_const_value.has_value())
        {
            auto& constant_value = ast_value->m_evaled_const_value.value();

            // NOTE: We need to let compiler know this constant function.
            walk_through_constant_to_record_function_ast(constant_value);

            // This value has been evaluated as constant value.
            m_ircontext.apply_eval_result(
                [&](BytecodeGenerateContext::EvalResult& result)
                {
                    result.deliver(m_ircontext,
                        this->constant_value(constant_value),
                        ast_value->m_LANG_determined_type.value());
                });
            return OKAY;
        }

        auto compile_result =
            m_passir_B_processers->process_node(this, lex, node_state, out_stack);

        if (compile_result == FAILED)
            m_ircontext.failed_eval_result();

        return compile_result;
    }
    void LangContext::walk_through_constant_to_record_function_ast(
        const ConstantValue& const_value)
    {
        switch (const_value.m_type)
        {
        case ConstantValue::Type::FUNCTION:
            m_ircontext.m_being_used_function_instance.insert(const_value.value_function());
            break;
        case ConstantValue::Type::STRUCT:
        {
            auto& struct_constant = const_value.value_struct();
            for (size_t idx = 0; idx < struct_constant.m_count; ++idx)
                walk_through_constant_to_record_function_ast(struct_constant.m_elements[idx]);
            break;
        }
        default:
            break;
        }
    }
#endif
}
