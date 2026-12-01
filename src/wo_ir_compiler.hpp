#pragma once

#include <cstring>
#include <memory>
#include <optional>
#include <string_view>
#include <string>
#include <vector>
#include <unordered_set>
#include <unordered_map>

#include "wo_const_string_pool.hpp"
#include "woort_irv2.h"

#ifndef WO_DISABLE_COMPILER
namespace wo
{
    namespace ast
    {
        class AstBase;
        struct AstValueFunction;
        struct ConstantValue;
    }

    struct REPLContext;

    struct NamedLabelInAst
    {
        ast::AstBase* m_ast;
        const char* m_label_name;

        bool operator == (const NamedLabelInAst& other) const
        {
            return m_ast == other.m_ast
                && 0 == strcmp(m_label_name, other.m_label_name);
        }
    };
}

template<>
struct std::hash<wo::NamedLabelInAst>
{
    size_t operator () (const wo::NamedLabelInAst& val) const
    {
        size_t h = std::hash<const void*>()(val.m_ast);
        h ^= std::hash<std::string_view>()(val.m_label_name) + 0x9e3779b9
            + (h << 6) + (h >> 2);
        return h;
    }
};

namespace wo
{
    /*
        A label. Until bind() it is only a placeholder: edges that jump to it are
        recorded on the label and emitted when bind() creates its block. Blocks are
        therefore created in source order: the fall-through path follows its
        conditional branch, and the back edge of a loop jumps backwards.
    */
    struct IRLabel
    {
        struct PendingEdge
        {
            woort_IRv2Block* m_from;

            // The condition; null for an unconditional jump.
            /* OPTIONAL */ const woort_IRv2Value* m_cond;

            // Jump when the condition is true / false.
            bool m_jump_if_true;

            // The other end of a conditional jump: the block control goes to when
            // the jump is not taken. It is laid out right after m_from.
            /* OPTIONAL */ woort_IRv2Block* m_fallthrough;
        };

        // The block, once there is one: created by bind(), or earlier by once().
        /* OPTIONAL */ woort_IRv2Block* m_block;

        // Edges that are recorded but not emitted yet.
        std::vector<PendingEdge> m_pending;
    };

    /*
        The IRv2 back end.
        passir calls these in order: an instruction is appended to the current
        block of the current function, a produced value is returned to the caller,
        and calls and constructors take their argument as a list. Where the
        operands are placed and which instruction is selected is decided by the
        lowering of IRv2.
    */
    class IRCompiler
    {
        struct IRFunction
        {
            woort_IRv2Function* m_function;

            // The block being written. m_terminated is true once it ended (a jump
            // that is not emitted yet counts): nothing more can be appended to it.
            woort_IRv2Block* m_block;
            bool m_terminated;

            // Target blocks that once() built ahead of time: until they are bound,
            // new blocks are inserted before them.
            std::vector<IRLabel*> m_markers;

            std::unordered_map<NamedLabelInAst, IRLabel*>
                m_local_named_labels;
            std::vector<std::unique_ptr<IRLabel>> m_labels;

            // The labels are owned: a frame moves, it does not copy.
            IRFunction() = default;
            IRFunction(IRFunction&&) = default;
            IRFunction& operator=(IRFunction&&) = default;
            IRFunction(const IRFunction&) = delete;
            IRFunction& operator=(const IRFunction&) = delete;
        };

        /* OPTIONAL */ woort_IRv2Compiler* m_compiler;

        std::vector<IRFunction> m_current_functions_stack;
        std::unordered_map<woort_IRv2Function*, woort_IRv2Block*> m_entry_blocks;

        // What each function returns: a block that cannot continue ends with
        // a return, which has to carry a value of that type.
        std::unordered_map<woort_IRv2Function*, woort_IRv2Type> m_return_types;

        // Script functions: one IRv2 function per AstValueFunction and compile.
        std::unordered_map<ast::AstValueFunction*, woort_IRv2Function*>
            m_script_functions;

        // Static slots are numbered in order of creation; the index is the one
        // the CodeEnv gets.
        std::vector<woort_IRv2Global*> m_globals;
        std::vector<woort_IRv2Type> m_global_types;

        // The declared type of every variable: a value stored into it takes that type.
        std::unordered_map<const woort_IRv2Variable*, woort_IRv2Type> m_variable_types;

        // Constant pool slots the caller fills after finish().
        struct RawSlot
        {
            enum class Kind
            {
                NATIVE,             // set_const_extern_function: a native call target
                EXTERN_CLOSURE,     // set_const_extern_closure: an extern function used as a value
                PRIOR_FUNCTION,     // set_const_script_closure: a script function of a prior REPL eval
            };

            Kind m_kind = Kind::NATIVE;
            woort_IRConstantIndex m_index = 0;
            woort_NativeFunction m_native = nullptr;
            std::string m_library_name;
            std::string m_symbol_name;
            const woort_Bytecode* m_address = nullptr;
        };

        std::vector<RawSlot> m_raw_slots;

        // The values handed out by the const_* functions, so that boxing one
        // stays a constant.
        std::unordered_set<const woort_IRv2Value*> m_constants;

        // The spreads built so far: a spread has no type of its own, which is
        // what tells a value list that a value stands for several.
        std::unordered_set<const woort_IRv2Value*> m_spreads;
        std::unordered_map<woort_NativeFunction, woort_IRConstantIndex>
            m_native_slots;
        std::unordered_map<woort_NativeFunction, woort_IRConstantIndex>
            m_extern_closure_slots;
        std::unordered_map<const woort_Bytecode*, woort_IRConstantIndex>
            m_prior_function_slots;

        // Loaded extern library handles for lifecycle binding to CodeEnv
        std::unordered_set<woort_Dylib*> m_loaded_extern_libs;

        IRCompiler(const IRCompiler&) = delete;
        IRCompiler(IRCompiler&&) = delete;
        IRCompiler& operator = (const IRCompiler&) = delete;
        IRCompiler& operator = (IRCompiler&&) = delete;

        // A new block of the current function, before the innermost marker if any.
        // Abandons the compiler on out-of-memory.
        /* OPTIONAL */ woort_IRv2Block* _new_block();

        // The block instructions go to: the current one, or a fresh (unreachable)
        // one when the current block already ended.
        /* OPTIONAL */ woort_IRv2Block* _live_block();

        IRLabel* _new_label();

        // Emits the edges recorded on the label, once it has a block.
        void _resolve(IRLabel* label);

        // Jumps to the target when cond is null, or when cond has the given value.
        void _branch(
            /* OPTIONAL */ const woort_IRv2Value* cond,
            bool jump_if_true,
            IRLabel* target);

        /* OPTIONAL */ const woort_IRv2Value* _const_raw(woort_IRConstantIndex index, woort_IRv2Type type);

        // The values of a list without the empty entries. False when a value is
        // neither typed nor a spread, which is a mistake of the caller: the
        // compiler is abandoned then.
        bool _collect(
            std::vector<const woort_IRv2Value*>& out,
            const std::vector<const woort_IRv2Value*>& values);

        // Reserves a constant pool slot of the given kind. Abandons on out-of-memory.
        bool _add_raw_slot(
            RawSlot::Kind kind,
            woort_NativeFunction function,
            const char* library_name,
            const char* symbol_name,
            const woort_Bytecode* address,
            woort_IRConstantIndex& out_index);

    public:
        IRCompiler();
        ~IRCompiler();

        void abondon();
        void reset();

    public:
        bool is_abondoned() const;

        /* ========== Functions ========== */

        // Adds a function (its entry block only). Does not change the current function.
        /* OPTIONAL */ woort_IRv2Function* new_function(
            /* OPTIONAL */ const char* name,
            const std::vector<woort_IRv2Type>& param_types,
            bool variadic,
            const std::vector<woort_IRv2Type>& captured_types,
            woort_IRv2Type return_type);

        // The IRv2 function built for a script function; null if there is none in
        // this compile.
        /* OPTIONAL */ woort_IRv2Function* find_function(ast::AstValueFunction* func);
        void add_function(ast::AstValueFunction* func, woort_IRv2Function* ir_function);

        // Continues a function built by new_function(), until pop_function().
        void push_function(woort_IRv2Function* ir_function);
        void pop_function();

        // The entry function: published as WOORT_DEFAULT_ENTRY, which woort_bootup() invokes.
        void set_entry(woort_IRv2Function* ir_function);

        // Publishes a function as an extern constant of the CodeEnv.
        void export_function(woort_IRv2Function* ir_function, std::string_view symbol);

        std::optional<woort_CodeEnv*> commit(const std::optional<REPLContext*>& repl_ctx);
        void add_extern_lib(woort_Dylib* lib);

        /* ========== Types ========== */

        // Presents a value as a value of another type. Only conversions that
        // cost nothing are done (INT, HANDLE, BOOL and NIL among each other, to
        // INT or HANDLE); otherwise the value is returned as it is and a type
        // that really does not fit is reported by the assertions of IRv2.
        /* OPTIONAL */ const woort_IRv2Value* convert(
            const woort_IRv2Value* value,
            woort_IRv2Type type);

        // Boxes a value: BOXDYN for the integer family and REAL, a free change
        // of type for everything else. A constant is boxed as a constant.
        /* OPTIONAL */ const woort_IRv2Value* box(const woort_IRv2Value* value);

        /* ========== Constants ========== */

        /* OPTIONAL */ const woort_IRv2Value* const_int(woort_Int value);
        /* OPTIONAL */ const woort_IRv2Value* const_handle(woort_Handle value);
        /* OPTIONAL */ const woort_IRv2Value* const_real(woort_Real value);
        /* OPTIONAL */ const woort_IRv2Value* const_bool(bool value);
        /* OPTIONAL */ const woort_IRv2Value* const_nil();
        /* OPTIONAL */ const woort_IRv2Value* const_string(std::string_view utf8);

        // The boxed form of an integer family, REAL or NIL constant. box() for
        // the others.
        /* OPTIONAL */ const woort_IRv2Value* const_box(const woort_IRv2Value* value);

        // A NIL, BOOL, INTEGER, HANDLE, REAL or PSTRING constant. For a function
        // see extern_closure(), prior_function() and mkclosure(); LangContext
        // builds a struct constant from its fields with const_struct().
        /* OPTIONAL */ const woort_IRv2Value* const_value(const ast::ConstantValue& constant);

        // A STRUCT constant: fields[i] is field i. Every field has to be a
        // constant of this compiler (is_constant()): a slot of add_constant()
        // is written after finish(), when the struct has been built already.
        /* OPTIONAL */ const woort_IRv2Value* const_struct(const std::vector<const woort_IRv2Value*>& fields);

        // Whether the value came out of a const_* function, const_struct() and
        // const_closure() included. A value bound to a slot of add_constant()
        // did not.
        bool is_constant(const woort_IRv2Value* value) const;

        // A native function as a call target. library_name / symbol_name let a
        // saved binary resolve it again by name; both may be null.
        /* OPTIONAL */ woort_IRv2Native* native(
            woort_NativeFunction function,
            woort_IRv2Type return_type,
            /* OPTIONAL */ const char* library_name,
            /* OPTIONAL */ const char* symbol_name);

        // An extern function as a value.
        /* OPTIONAL */ const woort_IRv2Value* extern_closure(
            woort_NativeFunction function,
            /* OPTIONAL */ const char* library_name,
            /* OPTIONAL */ const char* symbol_name);

        // A script function of a prior eval (another CodeEnv) as a value.
        /* OPTIONAL */ const woort_IRv2Value* prior_function(const woort_Bytecode* address);

        /* ========== Static Storage and Variables ========== */

        // A static slot, numbered in order of creation. It starts out nil.
        /* OPTIONAL */ woort_IRv2Global* global(woort_IRv2Type type, /* OPTIONAL */ const char* name);

        // The slot with an IRv2 index, for a Storage that only keeps the index.
        /* OPTIONAL */ woort_IRv2Global* global_at(woort_IRStaticIndex index);

        // The index of a slot: what woort_CodeEnv_set_static_value() and
        // woort_CodeEnv_get_static_value() take.
        woort_IRStaticIndex global_index(const woort_IRv2Global* g);

        // The types of all slots so far, by index: what the next REPL eval
        // reserves them with.
        const std::vector<woort_IRv2Type>& static_types() const
        {
            return m_global_types;
        }

        // Declares a mutable local of the current function. Emits nothing.
        /* OPTIONAL */ woort_IRv2Variable* variable(woort_IRv2Type type, /* OPTIONAL */ const char* name);

        /* ========== Values ========== */

        /* OPTIONAL */ const woort_IRv2Value* param(uint32_t index);
        /* OPTIONAL */ const woort_IRv2Value* capture(uint32_t index);

        /* OPTIONAL */ const woort_IRv2Value* load(const woort_IRv2Global* g);
        bool store(const woort_IRv2Global* g, const woort_IRv2Value* value);
        /* OPTIONAL */ const woort_IRv2Value* load_var(const woort_IRv2Variable* v);
        bool store_var(const woort_IRv2Variable* v, const woort_IRv2Value* value);

        /* --- PValue (mutable pointer-box) --- */
        /* OPTIONAL */ const woort_IRv2Value* mkpvalue(const woort_IRv2Value* src);
        /* OPTIONAL */ const woort_IRv2Value* loadpvalue(const woort_IRv2Value* ptr, woort_IRv2Type type);
        bool storepvalue(const woort_IRv2Value* ptr, const woort_IRv2Value* src);

        /* --- Arithmetic --- */
        /* OPTIONAL */ const woort_IRv2Value* add(const woort_IRv2Value* a, const woort_IRv2Value* b);
        /* OPTIONAL */ const woort_IRv2Value* sub(const woort_IRv2Value* a, const woort_IRv2Value* b);
        /* OPTIONAL */ const woort_IRv2Value* mul(const woort_IRv2Value* a, const woort_IRv2Value* b);

        // The check before an integer division or remainder is inserted by IRv2.
        /* OPTIONAL */ const woort_IRv2Value* div(const woort_IRv2Value* a, const woort_IRv2Value* b);
        /* OPTIONAL */ const woort_IRv2Value* mod(const woort_IRv2Value* a, const woort_IRv2Value* b);
        /* OPTIONAL */ const woort_IRv2Value* neg(const woort_IRv2Value* src);

        /* --- Comparison and Logic --- */
        /* OPTIONAL */ const woort_IRv2Value* cmp(
            woort_IRv2Predicate predicate,
            const woort_IRv2Value* a,
            const woort_IRv2Value* b);
        /* OPTIONAL */ const woort_IRv2Value* not_(const woort_IRv2Value* src);

        /* --- Type Conversions --- */
        /* OPTIONAL */ const woort_IRv2Value* cast(const woort_IRv2Value* src, woort_IRv2Type type);
        /* OPTIONAL */ const woort_IRv2Value* unbox(const woort_IRv2Value* src, woort_IRv2Type type);
        /* OPTIONAL */ const woort_IRv2Value* check(const woort_IRv2Value* src, woort_IRv2Type type);
        bool assert_type(const woort_IRv2Value* src, woort_IRv2Type type);

        /* --- Index --- */
        // container: a VEC, MAP, STRUCT or STRING value; the index of a STRUCT
        // must be a constant. type is the type of the value read: an element is
        // unboxed when that is INT, HANDLE, REAL or BOOL, and is read as its box
        // otherwise.
        /* OPTIONAL */ const woort_IRv2Value* get(
            woort_IRv2Type type,
            const woort_IRv2Value* container,
            const woort_IRv2Value* index);

        // Overwrites an element, a value under a key or a field. The key of a
        // MAP must exist; set_or_insert() adds it.
        bool set(const woort_IRv2Value* c, const woort_IRv2Value* idx, const woort_IRv2Value* val);
        bool set_or_insert(const woort_IRv2Value* c, const woort_IRv2Value* idx, const woort_IRv2Value* val);

        /* --- Spread --- */
        // The first count elements of a vector, as separate values. count is at
        // most 255. boxed: pass every element as its DYN box.
        /* OPTIONAL */ const woort_IRv2Value* spread(const woort_IRv2Value* vector, uint32_t count, bool boxed);

        // All the elements of a vector: the first fixed_count ones unboxed, the
        // rest boxed. Only valid as the last item of an argument list.
        /* OPTIONAL */ const woort_IRv2Value* spread_rest(const woort_IRv2Value* vector, uint32_t fixed_count);

        // The fields of a struct as separate values: field i is passed with type field_types[i].
        /* OPTIONAL */ const woort_IRv2Value* spread_struct(
            const woort_IRv2Value* structure,
            const std::vector<woort_IRv2Type>& field_types);

        /* --- Containers --- */
        // Elements and keys are boxed by the lowering; a null entry is skipped.
        /* OPTIONAL */ const woort_IRv2Value* mkvec(const std::vector<const woort_IRv2Value*>& elements);

        // items: keys and values one after the other, k0, v0, k1, v1, ...
        /* OPTIONAL */ const woort_IRv2Value* mkmap(const std::vector<const woort_IRv2Value*>& items);

        // fields[i] is field i, stored as given.
        /* OPTIONAL */ const woort_IRv2Value* mkstruct(const std::vector<const woort_IRv2Value*>& fields);
        /* OPTIONAL */ const woort_IRv2Value* mkunion(const woort_IRv2Value* payload, uint32_t union_id);

        /* --- Function Calls --- */
        // Calls a script function of this compile. The count argument of a
        // variadic callee is added by IRv2; the extra arguments are DYN.
        /* OPTIONAL */ const woort_IRv2Value* call(
            const woort_IRv2Function* target,
            const std::vector<const woort_IRv2Value*>& args);

        // Calls a closure value; the result has result_type. The count argument
        // of a variadic callee (the number of arguments after it) is args[0] and
        // is the caller's job. With a run-time spread IRv2 computes it instead:
        // do not pass one then.
        /* OPTIONAL */ const woort_IRv2Value* call_value(
            const woort_IRv2Value* func_val,
            woort_IRv2Type result_type,
            const std::vector<const woort_IRv2Value*>& args);

        // Calls a native function. The arguments are passed as they are.
        /* OPTIONAL */ const woort_IRv2Value* call_native(
            const woort_IRv2Native* target,
            const std::vector<const woort_IRv2Value*>& args);

        // Collects the extra arguments of the current (variadic) function into a vector.
        /* OPTIONAL */ const woort_IRv2Value* packargs();

        // captures[i] is what capture(i) yields inside the function.
        /* OPTIONAL */ const woort_IRv2Value* mkclosure(
            const woort_IRv2Function* function,
            const std::vector<const woort_IRv2Value*>& captures);

        // The closure of a function that captures nothing: a constant.
        /* OPTIONAL */ const woort_IRv2Value* const_closure(const woort_IRv2Function* function);

        /* --- Atomic --- */
        bool astore(const woort_IRv2Global* g, const woort_IRv2Value* src);
        /* OPTIONAL */ const woort_IRv2Value* aload(const woort_IRv2Global* g);
        bool cas(const woort_IRv2Global* g, const woort_IRv2Value* expected, const woort_IRv2Value* desired);

        /*
            Once-only initialization. flag: 0 uninitialized, 1 being initialized
            by another thread, 2 initialized.
            - 2: control jumps to target.
            - 0: the flag becomes 1 and control continues with the next
              instruction, which is expected to initialize and to store 2.
            - 1: wait for 2, then jump to target.
            The block of target is built here and laid out after the initialization.
        */
        bool once(const woort_IRv2Global* flag, IRLabel* target);

        /* --- Control Flow --- */
        IRLabel* new_label();
        IRLabel* named_label(ast::AstBase* ast, const char* label_name);

        void bind(IRLabel* label);
        void jmp(IRLabel* target);

        // Jumps to target when cond is true / false; otherwise execution continues.
        void jcc(const woort_IRv2Value* cond, IRLabel* target);
        void jccz(const woort_IRv2Value* cond, IRLabel* target);

        // Jumps to target when "a predicate b" holds.
        void jcc_cmp(
            woort_IRv2Predicate predicate,
            const woort_IRv2Value* a,
            const woort_IRv2Value* b,
            IRLabel* target);

        /* --- Return --- */
        // A value of the given type for a return that is never reached: a
        // constant wherever that is free, otherwise nil cast at run time. For
        // a type that is no value (VOID) there is none.
        /* OPTIONAL */ const woort_IRv2Value* never_read_value(woort_IRv2Type type);

        // value has the return type of the function, and is null when that is
        // VOID. Does nothing when the current block already ended.
        void ret(/* OPTIONAL */ const woort_IRv2Value* val);

        /* --- Debug --- */
        void nop();
        void debugtrap();

        // Aborts the program with the message. Nothing runs after it, so the
        // current block ends here: the panic is followed by a return of a value
        // nobody reads.
        void panic(const woort_IRv2Value* msg);

        /* --- Source Location --- */
        void push_srcloc(const ast::AstBase* node);
        void pop_srcloc();
    };
}
#endif
