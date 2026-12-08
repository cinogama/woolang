#include "wo_afx.hpp"

#include "wo_ir_compiler.hpp"
#include "wo_repl_context.hpp"
#include "wo_ast_base.hpp"
#include "wo_lang_ast.hpp"

namespace wo
{
    using namespace ast;
    using namespace std;
#ifndef WO_DISABLE_COMPILER
    namespace
    {
        /*
            When one side of an arithmetic or comparison operation comes from a
            `nothing` expression (delivered as NIL), give it the peer's type as a
            never-read placeholder.
        */
        void _promote_never_read_pair(
            IRCompiler& c,
            const woort_IRv2Value*& a,
            const woort_IRv2Value*& b)
        {
            const woort_IRv2Type ta = woort_IRv2_type_of(a);
            const woort_IRv2Type tb = woort_IRv2_type_of(b);

            if (ta == tb)
                return;

            if (ta == WOORT_IRv2_TYPE_NIL)
                a = c.never_read_value(tb);
            else if (tb == WOORT_IRv2_TYPE_NIL)
                b = c.never_read_value(ta);
        }
    }

    IRCompiler::IRCompiler()
    {
        m_compiler = woort_IRv2_compiler();

        static_assert(
            static_cast<void*>(nullptr) == static_cast<void*>(NULL));
    }
    IRCompiler::~IRCompiler()
    {
        if (m_compiler != nullptr)
            abondon();
    }

    void IRCompiler::abondon()
    {
        wo_assert(m_compiler != nullptr);

        m_current_functions_stack.clear();
        m_entry_blocks.clear();
        m_return_types.clear();
        m_native_returns_value.clear();
        m_script_functions.clear();
        m_globals.clear();
        m_global_types.clear();
        m_variable_types.clear();
        m_constants.clear();
        m_spreads.clear();

        woort_IRv2_close(m_compiler);
        m_compiler = nullptr;
    }

    bool IRCompiler::is_abondoned() const
    {
        return m_compiler == nullptr;
    }

    void IRCompiler::reset()
    {
        if (m_compiler != nullptr)
            abondon();

        m_loaded_extern_libs.clear();

        m_compiler = woort_IRv2_compiler();
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    woort_IRv2Block* IRCompiler::_new_block()
    {
        IRFunction& current = m_current_functions_stack.back();

        // With a target block that once() built ahead of time, new blocks go before it.
        woort_IRv2Block* const before =
            current.m_markers.empty() ? nullptr : current.m_markers.back()->m_block;

        woort_IRv2Block* const result = woort_IRv2_block(current.m_function, nullptr, 0, before);
        if (result == nullptr)
            abondon();

        return result;
    }

    woort_IRv2Block* IRCompiler::_live_block()
    {
        IRFunction& current = m_current_functions_stack.back();
        if (current.m_terminated)
        {
            // The current block ended, so what follows is unreachable: put it in a
            // fresh block, which finish() drops as a whole.
            current.m_block = _new_block();
            current.m_terminated = false;
        }
        return current.m_block;
    }

    IRLabel* IRCompiler::_new_label()
    {
        IRFunction& current = m_current_functions_stack.back();
        std::unique_ptr<IRLabel> label(new IRLabel{ nullptr, {} });
        IRLabel* const result = label.get();
        current.m_labels.push_back(std::move(label));
        return result;
    }

    void IRCompiler::_resolve(IRLabel* label)
    {
        if (label->m_block == nullptr)
            return;

        for (const IRLabel::PendingEdge& edge : label->m_pending)
        {
            bool ok;
            if (edge.m_cond == nullptr)
            {
                ok = woort_IRv2_br(edge.m_from, label->m_block, nullptr, 0);
            }
            else
            {
                ok = edge.m_jump_if_true
                    ? woort_IRv2_cond_br(edge.m_from, edge.m_cond,
                        label->m_block, nullptr, 0, edge.m_fallthrough, nullptr, 0)
                    : woort_IRv2_cond_br(edge.m_from, edge.m_cond,
                        edge.m_fallthrough, nullptr, 0, label->m_block, nullptr, 0);
            }

            if (!ok)
            {
                abondon();
                return;
            }
        }
        label->m_pending.clear();
    }

    void IRCompiler::_branch(
        const woort_IRv2Value* cond,
        bool jump_if_true,
        IRLabel* target)
    {
        if (cond != nullptr && woort_IRv2_type_of(cond) != WOORT_IRv2_TYPE_BOOL)
        {
            cond = convert(cond, WOORT_IRv2_TYPE_BOOL);
            if (is_abondoned())
                return;
        }

        IRFunction& current = m_current_functions_stack.back();

        // After a return or a break the block ended: the jump is unreachable and
        // goes to a fresh block, like any other instruction.
        woort_IRv2Block* const from = _live_block();
        if (from == nullptr)
            return;

        if (cond == nullptr)
        {
            target->m_pending.push_back(IRLabel::PendingEdge{
                from, nullptr, true, nullptr });
            current.m_terminated = true;
        }
        else
        {
            // Where execution continues when the jump is not taken: laid out right
            // after the current block.
            woort_IRv2Block* const fallthrough = _new_block();
            if (fallthrough == nullptr)
                return;

            target->m_pending.push_back(IRLabel::PendingEdge{
                from, cond, jump_if_true, fallthrough });
            current.m_block = fallthrough;
            current.m_terminated = false;
        }

        _resolve(target);
    }

    bool IRCompiler::_collect(
        std::vector<const woort_IRv2Value*>& out,
        const std::vector<const woort_IRv2Value*>& values)
    {
        out.clear();
        out.reserve(values.size());
        for (const woort_IRv2Value* const value : values)
        {
            if (value == nullptr)
                continue;

            out.push_back(value);
        }
        return true;
    }

    const woort_IRv2Value* IRCompiler::never_read_value(woort_IRv2Type type)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result =
            woort_IRv2_never_read_value(m_current_functions_stack.back().m_function, type);
        if (result == nullptr)
            abondon();
        return result;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    woort_IRv2Function* IRCompiler::new_function(
        const char* name,
        const std::vector<woort_IRv2Type>& param_types,
        bool variadic,
        const std::vector<woort_IRv2Type>& captured_types,
        std::optional<woort_IRv2Type> return_type)
    {
        if (is_abondoned())
            return nullptr;

        woort_IRv2Block* entry_block = nullptr;
        woort_IRv2Function* const result = woort_IRv2_function(
            m_compiler,
            name,
            param_types.empty() ? nullptr : param_types.data(),
            (uint32_t)param_types.size(),
            variadic,
            captured_types.empty() ? nullptr : captured_types.data(),
            (uint32_t)captured_types.size(),
            return_type.has_value() ? &return_type.value() : nullptr,
            &entry_block);

        if (result == nullptr || entry_block == nullptr)
        {
            abondon();
            return nullptr;
        }

        m_entry_blocks.emplace(result, entry_block);
        m_return_types.emplace(result, return_type);
        return result;
    }

    woort_IRv2Function* IRCompiler::find_function(ast::AstValueFunction* func)
    {
        const auto found = m_script_functions.find(func);
        return found == m_script_functions.end() ? nullptr : found->second;
    }

    void IRCompiler::add_function(ast::AstValueFunction* func, woort_IRv2Function* ir_function)
    {
        if (is_abondoned())
            return;

        m_script_functions.emplace(func, ir_function);
    }

    void IRCompiler::push_function(woort_IRv2Function* ir_function)
    {
        if (is_abondoned())
            return;

        const auto entry = m_entry_blocks.find(ir_function);
        wo_assert(entry != m_entry_blocks.end());
        if (entry == m_entry_blocks.end())
        {
            abondon();
            return;
        }

        IRFunction frame;
        frame.m_function = ir_function;
        frame.m_block = entry->second;
        frame.m_terminated = false;
        m_current_functions_stack.push_back(std::move(frame));
    }

    void IRCompiler::pop_function()
    {
        if (!is_abondoned())
            m_current_functions_stack.pop_back();
    }

    void IRCompiler::set_entry(woort_IRv2Function* ir_function)
    {
        if (is_abondoned())
            return;

        if (!woort_IRv2_set_entry(m_compiler, ir_function))
            abondon();
    }

    void IRCompiler::export_function(woort_IRv2Function* ir_function, std::string_view symbol)
    {
        if (is_abondoned())
            return;

        const std::string name(symbol);
        if (!woort_IRv2_function_export(ir_function, name.c_str()))
            abondon();
    }

    std::optional<woort_CodeEnv*> IRCompiler::commit(const std::optional<REPLContext*>& repl_ctx)
    {
        if (is_abondoned())
            return std::nullopt;

        // All function must be ended.
        wo_assert(m_current_functions_stack.empty());

        woort_CodeEnv* cenv;
        if (!woort_IRv2_finish(m_compiler, &cenv))
            return std::nullopt;

        /*
            Record the bytecode of every script function emitted in this compile
            session into m_prior_function_bytecode. This is a dedicated step, so
            every emitted function is recorded, including ones never referenced as
            a value (e.g. functions whose eval result was ignored). Without this, a
            prior-eval function missing from the map would be emitted again by the
            next REPL eval instead of being called in its prior CodeEnv.
        */
        if (repl_ctx.has_value())
        {
            auto& emitted = repl_ctx.value()->m_new_emitted_script_functions;
            for (ast::AstValueFunction* func : emitted)
            {
                const auto found = m_script_functions.find(func);
                if (found == m_script_functions.end())
                    continue;

                // The address is known only after finish().
                repl_ctx.value()->m_prior_function_bytecode[func] =
                    woort_IRv2_function_address(found->second);
            }
        }

        // Bind loaded extern libraries to the lifetime of the CodeEnv.
        bool ok = true;
        for (woort_Dylib* lib : m_loaded_extern_libs)
        {
            if (!woort_CodeEnv_add_extern_lib(cenv, lib))
            {
                ok = false;
                break;
            }
        }

        if (!ok)
        {
            woort_CodeEnv_drop(cenv);
            abondon();
            return std::nullopt;
        }

        abondon();
        return cenv;
    }

    void IRCompiler::add_extern_lib(woort_Dylib* lib)
    {
        (void)m_loaded_extern_libs.insert(lib);
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    const woort_IRv2Value* IRCompiler::convert(
        const woort_IRv2Value* value,
        woort_IRv2Type type)
    {
        if (is_abondoned() || value == nullptr)
            return value;

        const woort_IRv2Type from = woort_IRv2_type_of(value);
        if (from == type)
            return value;

        // A real `nil` converts to DYN by boxing; NIL from a `nothing`
        // expression takes an unread value of the required type.
        if (from == WOORT_IRv2_TYPE_NIL)
        {
            if (type == WOORT_IRv2_TYPE_DYN)
                return box(value);

            return never_read_value(type);
        }

        // BOOL -> INT costs nothing in IRv2.
        if (type == WOORT_IRv2_TYPE_INT && from == WOORT_IRv2_TYPE_BOOL)
            return cast(value, WOORT_IRv2_TYPE_INT);

        return value;
    }

    const woort_IRv2Value* IRCompiler::box(const woort_IRv2Value* value)
    {
        if (is_abondoned() || value == nullptr)
            return value;

        const woort_IRv2Type from = woort_IRv2_type_of(value);

        if (from == WOORT_IRv2_TYPE_DYN)
            return value;

        if (m_constants.find(value) != m_constants.end())
            return const_box(value);

        return cast(value, WOORT_IRv2_TYPE_DYN);
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

#define WO_IR_CONST(name, type, expression)                                        \
    const woort_IRv2Value* IRCompiler::name(type value)                            \
    {                                                                             \
        if (is_abondoned())                                                       \
            return nullptr;                                                       \
        const woort_IRv2Value* const result = expression;                         \
        if (result == nullptr)                                                    \
            abondon();                                                            \
        else                                                                      \
            m_constants.insert(result);                                           \
        return result;                                                            \
    }

    WO_IR_CONST(const_int, woort_Int, woort_IRv2_const_int(m_compiler, value))
    WO_IR_CONST(const_real, woort_Real, woort_IRv2_const_real(m_compiler, value))
    WO_IR_CONST(const_bool, bool, woort_IRv2_const_bool(m_compiler, value))

#undef WO_IR_CONST

    const woort_IRv2Value* IRCompiler::const_nil()
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_const_nil(m_compiler);
        if (result == nullptr)
            abondon();
        else
            m_constants.insert(result);
        return result;
    }

    const woort_IRv2Value* IRCompiler::const_string(std::string_view utf8)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_const_string(
            m_compiler, utf8.data(), utf8.size());
        if (result == nullptr)
            abondon();
        else
            m_constants.insert(result);
        return result;
    }

    const woort_IRv2Value* IRCompiler::const_box(const woort_IRv2Value* value)
    {
        if (is_abondoned() || value == nullptr)
            return value;

        const woort_IRv2Value* const result = woort_IRv2_const_box(m_compiler, value);
        if (result == nullptr)
            abondon();
        else
            m_constants.insert(result);
        return result;
    }

    const woort_IRv2Value* IRCompiler::const_value(const ast::ConstantValue& constant)
    {
        if (is_abondoned())
            return nullptr;

        switch (constant.m_type)
        {
        case ast::ConstantValue::Type::NIL:
            return const_nil();
        case ast::ConstantValue::Type::BOOL:
            return const_bool(constant.value_bool());
        case ast::ConstantValue::Type::INTEGER:
            return const_int(constant.value_integer());
        case ast::ConstantValue::Type::HANDLE:
            return const_int((woort_Int)constant.value_handle());
        case ast::ConstantValue::Type::REAL:
            return const_real(constant.value_real());
        case ast::ConstantValue::Type::PSTRING:
            return const_string(std::string_view(*constant.value_pstring()));
        default:
            // A struct is built from its fields (const_struct()) and a function
            // is produced by LangContext, which knows whether it is a script
            // function of this compile, an extern function or a function of a
            // prior eval.
            wo_unreachable("Unexpected ConstantValue type");
            return nullptr;
        }
    }

    const woort_IRv2Value* IRCompiler::const_struct(const std::vector<const woort_IRv2Value*>& fields)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_const_struct(
            m_compiler, fields.empty() ? nullptr : fields.data(), (uint32_t)fields.size());
        if (result == nullptr)
            abondon();
        else
            m_constants.insert(result);
        return result;
    }

    bool IRCompiler::is_constant(const woort_IRv2Value* value) const
    {
        return m_constants.find(value) != m_constants.end();
    }

    woort_IRv2Native* IRCompiler::native(
        woort_NativeFunction function,
        std::optional<woort_IRv2Type> return_type,
        const char* library_name,
        const char* symbol_name)
    {
        if (is_abondoned())
            return nullptr;

        woort_IRv2Native* const result = woort_IRv2_native(
            m_compiler,
            function,
            return_type.has_value() ? &return_type.value() : nullptr,
            library_name,
            symbol_name);
        if (result == nullptr)
            abondon();
        else
            m_native_returns_value.emplace(result, return_type.has_value());
        return result;
    }

    const woort_IRv2Value* IRCompiler::extern_closure(
        woort_NativeFunction function,
        const char* library_name,
        const char* symbol_name)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_const_extern_closure(
            m_compiler, function, library_name, symbol_name);
        if (result == nullptr)
            abondon();
        else
            m_constants.insert(result);
        return result;
    }

    const woort_IRv2Value* IRCompiler::prior_function(const woort_Bytecode* address)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_const_closure_at(m_compiler, address);
        if (result == nullptr)
            abondon();
        else
            m_constants.insert(result);
        return result;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    woort_IRv2Global* IRCompiler::global(woort_IRv2Type type, const char* name)
    {
        if (is_abondoned())
            return nullptr;

        woort_IRv2Global* const result = woort_IRv2_global(m_compiler, type, name);
        if (result == nullptr)
        {
            abondon();
            return nullptr;
        }

        m_globals.push_back(result);
        m_global_types.push_back(type);
        return result;
    }

    woort_IRv2Global* IRCompiler::global_at(woort_IRStaticIndex index)
    {
        if (is_abondoned())
            return nullptr;

        wo_assert(index < m_globals.size());
        return index < m_globals.size() ? m_globals[index] : nullptr;
    }

    woort_IRStaticIndex IRCompiler::global_index(const woort_IRv2Global* g)
    {
        const woort_IRStaticIndex index = woort_IRv2_global_index(g);

        // Storage keeps the index across REPL evals: it relies on the slots being numbered in order of creation.
        wo_assert(index < m_globals.size() && m_globals[index] == g);
        return index;
    }

    woort_IRv2Variable* IRCompiler::variable(woort_IRv2Type type, const char* name)
    {
        if (is_abondoned())
            return nullptr;

        woort_IRv2Variable* const result = woort_IRv2_variable(
            m_current_functions_stack.back().m_function, type, name);
        if (result == nullptr)
            abondon();
        else
            m_variable_types.emplace(result, type);
        return result;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    const woort_IRv2Value* IRCompiler::param(uint32_t index)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result =
            woort_IRv2_param(m_current_functions_stack.back().m_function, index);
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::capture(uint32_t index)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result =
            woort_IRv2_capture(m_current_functions_stack.back().m_function, index);
        if (result == nullptr)
            abondon();
        return result;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    const woort_IRv2Value* IRCompiler::load(const woort_IRv2Global* g)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_load(_live_block(), g);
        if (result == nullptr)
            abondon();
        return result;
    }

    bool IRCompiler::store(const woort_IRv2Global* g, const woort_IRv2Value* value)
    {
        if (is_abondoned())
            return false;

        if (!woort_IRv2_store(_live_block(), g,
                convert(value, m_global_types.at(global_index(g)))))
        {
            abondon();
            return false;
        }
        return true;
    }

    const woort_IRv2Value* IRCompiler::load_var(const woort_IRv2Variable* v)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_load_var(_live_block(), v);
        if (result == nullptr)
            abondon();
        return result;
    }

    bool IRCompiler::store_var(const woort_IRv2Variable* v, const woort_IRv2Value* value)
    {
        if (is_abondoned())
            return false;

        if (!woort_IRv2_store_var(_live_block(), v, convert(value, m_variable_types.at(v))))
        {
            abondon();
            return false;
        }
        return true;
    }

    const woort_IRv2Value* IRCompiler::mk_pvalue(const woort_IRv2Value* src)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_mk_pvalue(_live_block(), src);
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::load_pvalue(const woort_IRv2Value* ptr, woort_IRv2Type type)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_load_pvalue(_live_block(), ptr, type);
        if (result == nullptr)
            abondon();
        return result;
    }

    bool IRCompiler::store_pvalue(const woort_IRv2Value* ptr, const woort_IRv2Value* src)
    {
        if (is_abondoned())
            return false;

        if (!woort_IRv2_store_pvalue(_live_block(), ptr, src))
        {
            abondon();
            return false;
        }
        return true;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

#define WO_IR_BINARY_OP(name, api)                                                 \
    const woort_IRv2Value* IRCompiler::name(const woort_IRv2Value* a, const woort_IRv2Value* b)\
    {                                                                              \
        if (is_abondoned())                                                        \
            return nullptr;                                                        \
        _promote_never_read_pair(*this, a, b);                                     \
        if (is_abondoned())                                                        \
            return nullptr;                                                        \
        woort_IRv2Block* const block = _live_block();                              \
        if (block == nullptr)                                                      \
            return nullptr;                                                        \
        const woort_IRv2Value* const result = api(block, a, b);                    \
        if (result == nullptr)                                                     \
            abondon();                                                             \
        return result;                                                             \
    }

    WO_IR_BINARY_OP(add, woort_IRv2_add)
    WO_IR_BINARY_OP(sub, woort_IRv2_sub)
    WO_IR_BINARY_OP(mul, woort_IRv2_mul)
    WO_IR_BINARY_OP(div, woort_IRv2_div)
    WO_IR_BINARY_OP(mod, woort_IRv2_mod)

#undef WO_IR_BINARY_OP

    const woort_IRv2Value* IRCompiler::neg(const woort_IRv2Value* src)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_neg(_live_block(), src);
        if (result == nullptr)
            abondon();
        return result;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    const woort_IRv2Value* IRCompiler::cmp(
        woort_IRv2Predicate predicate,
        const woort_IRv2Value* a,
        const woort_IRv2Value* b)
    {
        if (is_abondoned())
            return nullptr;

        _promote_never_read_pair(*this, a, b);
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_cmp(_live_block(), predicate, a, b);
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::not_(const woort_IRv2Value* src)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_not(_live_block(), src);
        if (result == nullptr)
            abondon();
        return result;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    const woort_IRv2Value* IRCompiler::cast(const woort_IRv2Value* src, woort_IRv2Type type)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_cast(_live_block(), src, type);
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::unbox(const woort_IRv2Value* src, woort_IRv2Type type)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_unbox(_live_block(), src, type);
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::check(const woort_IRv2Value* src, woort_IRv2Type type)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_check(_live_block(), src, type);
        if (result == nullptr)
            abondon();
        return result;
    }

    bool IRCompiler::assert_type(const woort_IRv2Value* src, woort_IRv2Type type)
    {
        if (is_abondoned())
            return false;

        if (!woort_IRv2_assert_type(_live_block(), src, type))
        {
            abondon();
            return false;
        }
        return true;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    const woort_IRv2Value* IRCompiler::index_vec(
        const woort_IRv2Value* vec,
        const woort_IRv2Value* index,
        woort_IRv2Type value_type)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result =
            woort_IRv2_index_vec(_live_block(), vec, convert(index, WOORT_IRv2_TYPE_INT), value_type);
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::index_map(
        const woort_IRv2Value* map,
        const woort_IRv2Value* key,
        woort_IRv2Type value_type)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result =
            woort_IRv2_index_map(_live_block(), map, key, value_type);
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::index_string(
        const woort_IRv2Value* str,
        const woort_IRv2Value* index)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result =
            woort_IRv2_index_string(_live_block(), str, convert(index, WOORT_IRv2_TYPE_INT));
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::index_struct(
        const woort_IRv2Value* structure,
        uint32_t field,
        woort_IRv2Type type)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result =
            woort_IRv2_index_struct(_live_block(), structure, field, type);
        if (result == nullptr)
            abondon();
        return result;
    }

    bool IRCompiler::set_vec(
        const woort_IRv2Value* vec,
        const woort_IRv2Value* index,
        const woort_IRv2Value* val)
    {
        if (is_abondoned())
            return false;

        if (!woort_IRv2_set_vec(_live_block(), vec, convert(index, WOORT_IRv2_TYPE_INT), val))
        {
            abondon();
            return false;
        }
        return true;
    }

    bool IRCompiler::set_map(
        const woort_IRv2Value* map,
        const woort_IRv2Value* key,
        const woort_IRv2Value* val)
    {
        if (is_abondoned())
            return false;

        if (!woort_IRv2_set_map(_live_block(), map, key, val))
        {
            abondon();
            return false;
        }
        return true;
    }

    bool IRCompiler::set_or_insert_map(
        const woort_IRv2Value* map,
        const woort_IRv2Value* key,
        const woort_IRv2Value* val)
    {
        if (is_abondoned())
            return false;

        if (!woort_IRv2_set_or_insert_map(_live_block(), map, key, val))
        {
            abondon();
            return false;
        }
        return true;
    }

    bool IRCompiler::set_struct(
        const woort_IRv2Value* structure,
        uint32_t field,
        const woort_IRv2Value* val)
    {
        if (is_abondoned())
            return false;

        if (!woort_IRv2_set_struct(_live_block(), structure, field, val))
        {
            abondon();
            return false;
        }
        return true;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    const woort_IRv2Value* IRCompiler::spread(const woort_IRv2Value* vector, uint32_t count, bool boxed)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_spread(_live_block(), vector, count, boxed);
        if (result == nullptr)
            abondon();
        else
            m_spreads.insert(result);
        return result;
    }

    const woort_IRv2Value* IRCompiler::spread_rest(const woort_IRv2Value* vector, uint32_t fixed_count, bool boxed)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result =
            woort_IRv2_spread_rest(_live_block(), vector, fixed_count, boxed);
        if (result == nullptr)
            abondon();
        else
            m_spreads.insert(result);
        return result;
    }

    const woort_IRv2Value* IRCompiler::spread_struct(
        const woort_IRv2Value* structure,
        const std::vector<woort_IRv2SpreadFieldMode>& field_modes)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_spread_struct(
            _live_block(), structure,
            field_modes.empty() ? nullptr : field_modes.data(),
            (uint32_t)field_modes.size());
        if (result == nullptr)
            abondon();
        else
            m_spreads.insert(result);
        return result;
    }

    bool IRCompiler::is_spread(const woort_IRv2Value* value) const
    {
        return m_spreads.find(value) != m_spreads.end();
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    const woort_IRv2Value* IRCompiler::const_closure(const woort_IRv2Function* function)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_const_closure(m_compiler, function);
        if (result == nullptr)
            abondon();
        else
            m_constants.insert(result);
        return result;
    }

    const woort_IRv2Value* IRCompiler::mk_vec(const std::vector<const woort_IRv2Value*>& elements)
    {
        if (is_abondoned())
            return nullptr;

        std::vector<const woort_IRv2Value*> items;
        if (!_collect(items, elements))
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_mk_vec(
            _live_block(), items.empty() ? nullptr : items.data(), (uint32_t)items.size());
        if (result == nullptr)
            abondon();
        return result;
    }

    // values: keys and values one after the other, k0, v0, k1, v1, ...
    const woort_IRv2Value* IRCompiler::mk_map(const std::vector<const woort_IRv2Value*>& keys_and_values)
    {
        if (is_abondoned())
            return nullptr;

        std::vector<const woort_IRv2Value*> items;
        if (!_collect(items, keys_and_values) || items.size() % 2 != 0)
        {
            if (!is_abondoned())
                abondon();
            return nullptr;
        }

        const woort_IRv2Value* const result = woort_IRv2_mk_map(
            _live_block(), items.empty() ? nullptr : items.data(), (uint32_t)items.size());
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::mk_struct(const std::vector<const woort_IRv2Value*>& fields)
    {
        if (is_abondoned())
            return nullptr;

        std::vector<const woort_IRv2Value*> items;
        if (!_collect(items, fields))
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_mk_struct(
            _live_block(), items.empty() ? nullptr : items.data(), (uint32_t)items.size());
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::mk_union(const woort_IRv2Value* payload, uint32_t union_id)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_mk_union(_live_block(), payload, union_id);
        if (result == nullptr)
            abondon();
        return result;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    const woort_IRv2Value* IRCompiler::call(
        const woort_IRv2Function* target,
        const std::vector<const woort_IRv2Value*>& args)
    {
        if (is_abondoned())
            return nullptr;

        std::vector<const woort_IRv2Value*> list;
        if (!_collect(list, args))
            return nullptr;

        const bool has_return = m_return_types.at(target).has_value();
        woort_IRv2Value* result = nullptr;
        if (!woort_IRv2_call(
            _live_block(),
            target,
            list.empty() ? nullptr : list.data(),
            (uint32_t)list.size(),
            has_return ? &result : nullptr))
        {
            abondon();
            return nullptr;
        }
        return result;
    }

    const woort_IRv2Value* IRCompiler::call_value(
        const woort_IRv2Value* func_val,
        std::optional<woort_IRv2Type> result_type,
        const std::vector<const woort_IRv2Value*>& args)
    {
        if (is_abondoned())
            return nullptr;

        std::vector<const woort_IRv2Value*> list;
        if (!_collect(list, args))
            return nullptr;

        woort_IRv2Value* result = nullptr;
        if (!woort_IRv2_call_value(
            _live_block(),
            func_val,
            result_type.has_value() ? &result_type.value() : nullptr,
            list.empty() ? nullptr : list.data(),
            (uint32_t)list.size(),
            result_type.has_value() ? &result : nullptr))
        {
            abondon();
            return nullptr;
        }
        return result;
    }

    const woort_IRv2Value* IRCompiler::call_native(
        const woort_IRv2Native* target,
        const std::vector<const woort_IRv2Value*>& args)
    {
        if (is_abondoned())
            return nullptr;

        std::vector<const woort_IRv2Value*> list;
        if (!_collect(list, args))
            return nullptr;

        const bool has_return = m_native_returns_value.at(target);
        woort_IRv2Value* result = nullptr;
        if (!woort_IRv2_call_native(
            _live_block(),
            target,
            list.empty() ? nullptr : list.data(),
            (uint32_t)list.size(),
            has_return ? &result : nullptr))
        {
            abondon();
            return nullptr;
        }
        return result;
    }

    const woort_IRv2Value* IRCompiler::pack_args()
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_pack_args(_live_block());
        if (result == nullptr)
            abondon();
        return result;
    }

    const woort_IRv2Value* IRCompiler::mk_closure(
        const woort_IRv2Function* function,
        const std::vector<const woort_IRv2Value*>& captures)
    {
        if (is_abondoned())
            return nullptr;

        std::vector<const woort_IRv2Value*> list;
        if (!_collect(list, captures))
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_mk_closure(
            _live_block(), function, list.empty() ? nullptr : list.data(), (uint32_t)list.size());
        if (result == nullptr)
            abondon();
        return result;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    bool IRCompiler::a_store(const woort_IRv2Global* g, const woort_IRv2Value* src)
    {
        if (is_abondoned())
            return false;

        if (!woort_IRv2_a_store(_live_block(), g, src))
        {
            abondon();
            return false;
        }
        return true;
    }

    const woort_IRv2Value* IRCompiler::a_load(const woort_IRv2Global* g)
    {
        if (is_abondoned())
            return nullptr;

        const woort_IRv2Value* const result = woort_IRv2_a_load(_live_block(), g);
        if (result == nullptr)
            abondon();
        return result;
    }

    bool IRCompiler::cas(
        const woort_IRv2Global* g,
        const woort_IRv2Value* expected,
        const woort_IRv2Value* desired)
    {
        if (is_abondoned())
            return false;

        if (woort_IRv2_cas(_live_block(), g, expected, desired) == nullptr)
        {
            abondon();
            return false;
        }
        return true;
    }

    bool IRCompiler::once(const woort_IRv2Global* flag, IRLabel* target)
    {
        if (is_abondoned())
            return false;

        IRFunction& current = m_current_functions_stack.back();

        if (target->m_block == nullptr)
        {
            // The target block is built now, at the end; until it is bound, new
            // blocks are inserted before it.
            target->m_block = _new_block();
            if (target->m_block == nullptr)
                return false;

            current.m_markers.push_back(target);
        }

        if (!woort_IRv2_once(_live_block(), flag, target->m_block))
        {
            abondon();
            return false;
        }

        _resolve(target);
        return true;
    }

    /////////////////////////////////////////////////////////////////////////////////////////////////////

    IRLabel* IRCompiler::new_label()
    {
        if (is_abondoned())
            return nullptr;
        return _new_label();
    }

    IRLabel* IRCompiler::named_label(ast::AstBase* ast_node, const char* label_name)
    {
        if (is_abondoned())
            return nullptr;

        IRFunction& current = m_current_functions_stack.back();

        NamedLabelInAst key{ ast_node, label_name };

        auto found = current.m_local_named_labels.find(key);
        if (found != current.m_local_named_labels.end())
            return found->second;

        IRLabel* const label = _new_label();
        if (label != nullptr)
            current.m_local_named_labels.emplace(key, label);
        return label;
    }

    void IRCompiler::bind(IRLabel* label)
    {
        if (is_abondoned())
            return;

        IRFunction& current = m_current_functions_stack.back();

        // A label always gets a block of its own, even when nothing jumps to it
        // yet: a jump added later (a loop back edge) must enter exactly here,
        // not at the top of whatever block is being written, and the entry block
        // must never be a jump target.
        if (label->m_block == nullptr)
            label->m_block = _new_block();

        if (label->m_block == nullptr)
            return;

        if (!current.m_terminated)
        {
            if (!woort_IRv2_br(current.m_block, label->m_block, nullptr, 0))
            {
                abondon();
                return;
            }
            current.m_terminated = true;
        }

        current.m_block = label->m_block;
        current.m_terminated = false;

        // A block built ahead of time by once() is no longer where new blocks go before.
        const auto marker = std::find(
            current.m_markers.begin(), current.m_markers.end(), label);
        if (marker != current.m_markers.end())
            current.m_markers.erase(marker);

        _resolve(label);
    }

    void IRCompiler::jmp(IRLabel* target)
    {
        if (is_abondoned())
            return;
        _branch(nullptr, true, target);
    }

    void IRCompiler::jcc(const woort_IRv2Value* cond, IRLabel* target)
    {
        if (is_abondoned())
            return;
        _branch(cond, true, target);
    }

    void IRCompiler::jccz(const woort_IRv2Value* cond, IRLabel* target)
    {
        if (is_abondoned())
            return;
        _branch(cond, false, target);
    }

    void IRCompiler::jcc_cmp(
        woort_IRv2Predicate predicate,
        const woort_IRv2Value* a,
        const woort_IRv2Value* b,
        IRLabel* target)
    {
        if (is_abondoned())
            return;

        const woort_IRv2Value* const cond = cmp(predicate, a, b);
        if (cond == nullptr)
            return;

        jcc(cond, target);
    }

    void IRCompiler::ret(const woort_IRv2Value* val)
    {
        if (is_abondoned())
            return;

        IRFunction& current = m_current_functions_stack.back();
        if (current.m_terminated)
            // Unreachable: the block ended already, e.g. with the return before this one.
            return;

        if (!woort_IRv2_ret(current.m_block, val))
        {
            abondon();
            return;
        }

        current.m_terminated = true;
    }

    void IRCompiler::nop()
    {
        if (is_abondoned())
            return;

        if (!woort_IRv2_nop(_live_block()))
            abondon();
    }

    void IRCompiler::debug_trap()
    {
        if (is_abondoned())
            return;

        if (!woort_IRv2_debug_trap(_live_block()))
            abondon();
    }

    void IRCompiler::panic(const woort_IRv2Value* msg)
    {
        if (is_abondoned())
            return;

        IRFunction& current = m_current_functions_stack.back();
        woort_IRv2Block* const block = _live_block();
        if (block == nullptr)
            return;

        if (!woort_IRv2_panic(block, msg))
        {
            abondon();
            return;
        }

        // Nothing runs after a panic. The block still has to end, and a function
        // that returns a value ends with a return of that type.
        const std::optional<woort_IRv2Type> return_type = m_return_types.at(current.m_function);
        const woort_IRv2Value* never_read = nullptr;
        if (return_type.has_value())
        {
            never_read = never_read_value(return_type.value());
            if (never_read == nullptr)
                return;
        }

        if (!woort_IRv2_ret(block, never_read))
        {
            abondon();
            return;
        }

        current.m_terminated = true;
    }

    void IRCompiler::push_srcloc(const ast::AstBase* node)
    {
        if (is_abondoned())
            return;

        if (!woort_IRv2_push_srcloc(
            m_current_functions_stack.back().m_function,
            node->source_location.source_file->c_str(),
            (uint32_t)node->source_location.begin_at.row,
            (uint32_t)node->source_location.begin_at.column,
            (uint32_t)node->source_location.end_at.row,
            (uint32_t)node->source_location.end_at.column))
            abondon();
    }

    void IRCompiler::pop_srcloc()
    {
        if (!is_abondoned())
            woort_IRv2_pop_srcloc(m_current_functions_stack.back().m_function);
    }
#endif
}
