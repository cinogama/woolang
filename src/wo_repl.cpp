#include "wo_afx.hpp"

#include "wo_lang_parser.hpp"
#include "wo_source_file_manager.hpp"

#include <cstring>
#include <sstream>
#include <unordered_set>
using namespace std;
using namespace wo;
using namespace ast;

#ifndef WO_DISABLE_COMPILER

// Factory declared in wo_api_impl.cpp, used to create wo_CompileErrors from a lexer.
namespace wo
{
    wo_CompileErrors* make_compile_errors(optional<unique_ptr<lexer>> lex);

    woort_IRv2DebugLevel to_irv2_debug_level(wo_debug_level level);
}

struct _wo_ReplSession
{
    // Persistent compiler state: accumulates symbols/types across evaluations.
    unique_ptr<LangContext> m_lang_context;

    // REPL-only state extracted from LangContext / IRCompiler.
    REPLContext m_repl_context;

    // REPL-owned string pool. Detached from thread-local between evals;
    // installed via repl_tls_guard at each wo_repl_eval entry so that the
    // caller's TLS is not held for the session lifetime. Keeps all
    // wo_pstring_t values alive across the whole session.
    optional<wstring_pool*> m_repl_pool;

    // REPL-owned AST arena. Accumulates AST nodes across evals; installed
    // into thread-local via repl_tls_guard and extracted back on exit.
    // Needs to persist for template instantiation, error "defined here"
    // pointers, etc.
    AstAllocator m_repl_ast_arena;

    // Persistent VM: survives across evaluations, holds runtime state.
    optional<woort_vm*> m_vm;

    // Session-owned REPL printer. Bare-expression echoes (AstEchoForREPL) are
    // buffered here via the woostd_repl_print_* native functions during
    // wo_repl_eval; flushed (invoking the user callback, or stdout) after each
    // successful evaluation. m_repl_printer tracks whether creation succeeded.
    optional<woort_REPLPrinter*> m_repl_printer;

    // Flat snapshot of ALL static storage slots from the last booted CodeEnv.
    // m_static_values[i] is the runtime value at IRv2 static slot i.
    // Preserved across evals by bulk-reserving slots [0..N-1] in each new
    // IRCompiler, injecting the saved values into the new CodeEnv, then
    // re-snapshoting after boot. This uniformly handles globals, namespace-
    // scoped variables, and function-local statics without per-symbol
    // tracking: symbols retain their m_IR_storage across evals, and the
    // reserved range keeps their indices valid.
    vector<woort_Value> m_static_values;

    // The type of every slot m_static_values has an entry for, in the same
    // order: a slot is reserved in the next eval with its type, which is what
    // IRv2 selects instructions by.
    std::vector<woort_IRv2Type> m_static_types;

    // CodeEnvs that introduced new static variables or script functions are
    // kept alive so that closures defined in prior lines remain callable and
    // static storage stays valid. CodeEnvs from pure-expression evals (no new
    // definitions) are dropped immediately — nothing references them later.
    vector<woort_CodeEnv*> m_cenv_history;

    size_t m_line_counter;
    size_t m_repl_seq_num;

    // The debug level of every eval's compilation, kept for its lexer so that
    // macros defined in the session are compiled with the same level.
    woort_IRv2DebugLevel m_debug_level;

    // Session-stable logical source identity. Every REPL eval's lexer is
    // constructed with this as `source_group`, while each gets a unique
    // `source_path` ("<repl N @ ptr>") for VFS source rendering. This way
    // every REPL snippet shares one semantic identity, so the compiler's
    // source-file-based mechanisms (using-namespace map, LOCAL access
    // check, import visibility) work across evals as if they were in the
    // same file.
    wo_pstring_t m_repl_group_token;

    // All source paths imported by prior lines (stdlib, etc.), plus the full
    // import-relationship tree and the export-import map. Each new line
    // inherits these so imports persist across the session. All three are
    // saved/restored verbatim (not flattened) so the transitive closure
    // maintained by record_import_relationship and the re-export chains
    // survive across evals, and the symbol-import visibility check
    // (check_source_has_been_imported_by_specify_source) behaves correctly.
    // wo_pstring_t values are kept alive by m_repl_pool.
    lexer::imported_source_path_set_t m_linked_script_path_set;
    lexer::who_import_me_map_t m_who_import_me_map_tree;
    lexer::who_import_me_map_t m_export_import_map;

    _wo_ReplSession(
        woort_REPLPrinter_ResultCallback callback, void* param,
        woort_IRv2DebugLevel debug_level);
    ~_wo_ReplSession();

    _wo_ReplSession(const _wo_ReplSession&) = delete;
    _wo_ReplSession(_wo_ReplSession&&) = delete;
    _wo_ReplSession& operator=(const _wo_ReplSession&) = delete;
    _wo_ReplSession& operator=(_wo_ReplSession&&) = delete;
};

// ===================================================================
//  TLS guard — scopes thread-local state to each wo_repl_eval call
// ===================================================================

namespace wo
{
namespace
{
// Installs the REPL's string pool and AST arena into thread-local storage
// on construction; restores the caller's previous TLS on destruction.
// This ensures TLS is only modified for the duration of an eval (or
// session construction/destruction), not held across the session lifetime.
struct repl_tls_guard
{
    _wo_ReplSession&              S;
    wstring_pool::tls_state   saved_pool;
    AstAllocator         saved_ast;
    bool                 m_had_outer_ast;

    explicit repl_tls_guard(_wo_ReplSession& s)
        : S(s)
        , saved_pool{ nullptr, 0 }
        , m_had_outer_ast(false)
    {
        // --- String pool ---
        // Allocate a fresh session-private pool on first use. Do NOT use
        // begin_new_pool(): that helper is refcount-based and only bumps the
        // count on whatever pool is currently installed in TLS instead of
        // allocating a new one. When this session is created while another
        // REPL eval cycle already has its pool installed (nested
        // wo_repl_eval / nested session construction), begin_new_pool()
        // would alias the outer session's pool, scrambling the TLS
        // save/restore: the outer guard would later capture a zeroed TLS
        // and permanently lose its pool. The REPL owns and frees this pool
        // itself (see ~_wo_ReplSession), so bypass TLS refcounting here.
        if (!S.m_repl_pool.has_value())
            S.m_repl_pool.emplace(new wstring_pool());

        // Install REPL pool into thread-local, saving caller's state.
        saved_pool =
            wstring_pool::exchange_this_thread_pool({ S.m_repl_pool.value(), 1 });

        // --- AST arena (two-step exchange to satisfy assertion) ---
        // Step 1: extract current thread-local into saved_ast (empty param).
        m_had_outer_ast = AstBase::exchange_this_thread_ast(saved_ast);
        // Step 2: install REPL arena (thread-local is now empty).
        AstBase::exchange_this_thread_ast(S.m_repl_ast_arena);
    }

    ~repl_tls_guard()
    {
        // Extract REPL arena back from thread-local.
        AstBase::exchange_this_thread_ast(S.m_repl_ast_arena);
        if (m_had_outer_ast)
        {
            // Restore caller's AST (thread-local is now empty).
            AstBase::exchange_this_thread_ast(saved_ast);
        }
        else
        {
            // No caller AST to restore: release the AST allocator wrapper
            // that exchange_this_thread_ast allocated in thread-local
            // storage (same cleanup compile_entry and LSPv2 perform).
            AstBase::clean_this_thread_ast();
        }

        // Restore caller's pool, save REPL pool back.
        auto cur = wstring_pool::exchange_this_thread_pool(saved_pool);
        S.m_repl_pool = cur.pool;
    }

    repl_tls_guard(const repl_tls_guard&)            = delete;
    repl_tls_guard(repl_tls_guard&&)                 = delete;
    repl_tls_guard& operator=(const repl_tls_guard&) = delete;
    repl_tls_guard& operator=(repl_tls_guard&&)      = delete;
};
} // namespace
}

// ===================================================================
//  Lifecycle
// ===================================================================

    _wo_ReplSession::_wo_ReplSession(
        woort_REPLPrinter_ResultCallback callback, void* param,
        woort_IRv2DebugLevel debug_level)
    : m_repl_pool(nullopt)
    , m_vm(nullopt)
    , m_line_counter(0)
    , m_repl_seq_num(0)
    , m_debug_level(debug_level)
    , m_repl_group_token(nullptr)
    {
        woort_vm* const vm = woort_vm_create();
        if (vm != nullptr)
            m_vm.emplace(vm);

        // Install REPL TLS (creates the session string pool on first use).
        // The guard detaches TLS when construction completes so the caller's
        // thread-local state is not held for the session lifetime.
        repl_tls_guard guard(*this);

        // Allocate the session-stable logical source identity. Every REPL eval
        // carries this in source_location.source_group (not source_file, which
        // holds the unique per-snippet VFS path) so compiler-semantic
        // mechanisms (using-namespace, LOCAL access, import visibility) treat
        // all snippets as the same file. The session pointer disambiguates
        // concurrent sessions in the same process.
        {
            char group_buf[48];
            (void)snprintf(group_buf, sizeof(group_buf), "<Repl[%p]>", this);
            m_repl_group_token = wstring_pool::get_pstr(group_buf);
        }

        // Persistent compiler state.
        m_lang_context = make_unique<LangContext>(debug_level);

        // Wire REPLContext into LangContext so the compiler passes and
        // IRCompiler::commit() can access REPL state.
        m_lang_context->m_repl_context = &m_repl_context;

        // Pre-register builtin types at session creation so they are always
        // present before any wo_repl_eval snapshot/rollback.
        m_lang_context->pass_0_5_register_builtin_types();
        m_repl_context.m_builtin_types_registered = true;

        // Enable pvalue-indirect storage for mutable static variables so that
        // closures defined in prior evals (FAR CALL into a prior CodeEnv) can
        // share mutable state with the current eval through a common GC box.
        m_repl_context.m_pvalue_indirect_for_mutable_statics = true;

        // Create the REPL printer that buffers bare-expression echoes. The
        // callback (if any) receives flushed UTF-8 text after each eval; a NULL
        // callback flushes to stdout. Expose the printer to the IR generator
        // (REPLEchoIRGenerator) via REPLContext so the woostd_repl_print_*
        // native calls receive it as their first argument.
        woort_REPLPrinter* created_printer = nullptr;
        if (woort_REPLPrinter_create(callback, param, &created_printer))
            m_repl_printer.emplace(created_printer);

        m_repl_context.m_repl_printer = m_repl_printer;
    }

_wo_ReplSession::~_wo_ReplSession()
{
    // Phase 1: cleanup under REPL TLS.
    {
        repl_tls_guard guard(*this);

        for (size_t i = 0; i <= m_repl_seq_num; ++i)
        {
            char repl_vfs_path[64];
            (void)snprintf(
                repl_vfs_path,
                sizeof(repl_vfs_path),
                "<Repl[%p]:%zu>",
                this,
                i);
            (void)woort_vfs_remove(repl_vfs_path);
        }

        // Drop all session CodeEnvs.
        for (woort_CodeEnv* cenv : m_cenv_history)
            woort_codeenv_drop(cenv);
        m_cenv_history.clear();

        // Destroy VM (swap out first to avoid GC deadlock).
        if (m_vm.has_value())
        {
            woort_vm_close(m_vm.value());
            m_vm.reset();
        }

        // Destroy LangContext (releases symbol table, type table, etc.).
        m_lang_context.reset();

        // Destroy the REPL printer (drops any unflushed buffered output).
        if (m_repl_printer.has_value())
            woort_REPLPrinter_destroy(m_repl_printer.value());

        m_repl_context.m_repl_printer.reset();

        // guard destructor detaches TLS here.
    }

    // Phase 2: free REPL-owned TLS resources (no TLS needed — AST node
    // destructors and operator delete do not touch thread-local state).
    // m_repl_ast_arena is a member; its destructor runs automatically.
    delete m_repl_pool.value();
    m_repl_pool.reset();
}

// ===================================================================
//  Internal helpers
// ===================================================================

namespace wo
{
namespace
{
void rollback_new_symbols(
    lang_Scope* root_scope,
    const unordered_set<const lang_Symbol*>& known_symbols)
{
    auto& syms = root_scope->m_defined_symbols;
    for (auto it = syms.begin(); it != syms.end(); )
    {
        lang_DefinedSymbols& defined_symbols = it->second;

        if (defined_symbols.m_unique_symbol.has_value()
            && known_symbols.find(defined_symbols.m_unique_symbol.value().get())
                == known_symbols.end())
        {
            defined_symbols.m_unique_symbol.reset();
        }

        auto& local_symbols = defined_symbols.m_local_symbols;
        for (auto local_it = local_symbols.begin(); local_it != local_symbols.end(); )
        {
            if (known_symbols.find(local_it->get()) == known_symbols.end())
                local_it = local_symbols.erase(local_it);
            else
                ++local_it;
        }

        if (!defined_symbols.m_unique_symbol.has_value()
            && defined_symbols.m_local_symbols.empty())
            it = syms.erase(it);
        else
            ++it;
    }
}
}
}

// ===================================================================
//  Public API
// ===================================================================

wo_ReplSession* wo_repl_create_with_debug_level(
    /* OPTIONAL */ woort_REPLPrinter_ResultCallback callback,
    /* OPTIONAL */ void* callback_user_param,
    wo_debug_level debug_level)
{
    auto* s = new (nothrow) _wo_ReplSession(
        callback, callback_user_param, to_irv2_debug_level(debug_level));
    if (s == nullptr
        || !s->m_vm.has_value()
        || s->m_lang_context == nullptr
        || !s->m_repl_printer.has_value())
    {
        delete s;
        return nullptr;
    }
    return reinterpret_cast<wo_ReplSession*>(s);
}

wo_ReplSession* wo_repl_create(
    /* OPTIONAL */ woort_REPLPrinter_ResultCallback callback,
    /* OPTIONAL */ void* callback_user_param)
{
    return wo_repl_create_with_debug_level(
        callback, callback_user_param, WO_DEBUG_DEFAULT);
}

void wo_repl_destroy(wo_ReplSession* session)
{
    delete reinterpret_cast<_wo_ReplSession*>(session);
}

wo_repl_result wo_repl_eval(
    wo_ReplSession* session,
    woort_U8CString src,
    wo_CompileErrors** out_errors)
{
    if (session == nullptr || src == nullptr)
        return WO_REPL_COMPILE_ERROR;

    auto* S = reinterpret_cast<_wo_ReplSession*>(session);
    auto* lc = S->m_lang_context.get();

    // Install REPL TLS state (string pool + AST arena) for the duration
    // of this eval. Restored automatically on every return path.
    repl_tls_guard tls_guard(*S);

    // --- 1. Reset IR context (fresh IRCompiler for this line) ---
    lc->m_ircontext.reset();

    // Clear the per-eval transient scratch of REPL-owned emitted functions.
    // commit() consumes it; clearing here also drops stale pointers from a
    // failed prior eval (whose process() aborted before reaching commit()).
    lc->m_repl_context.value()->clean_emitted_script_funcs();

    // --- 2. Reserve static slots for carried-over values ---
    // Re-create the carried-over static slot range [0..N-1] in the new
    // IRCompiler so that symbols from prior evals (which retain their
    // m_IR_storage indices) point to valid slots. New statics allocated
    // during this line's compilation will get indices >= N.
    const size_t carry_count = S->m_static_values.size();
    for (size_t i = 0; i < carry_count; ++i)
        lc->m_ircontext.c().global(S->m_static_types[i], nullptr);

    // --- 3. Reset scope stack to root ---
    while (lc->m_scope_stack.size() > 1)
        lc->m_scope_stack.pop();
    auto* root_ns = lc->m_root_namespace.get();
    lc->m_scope_stack.top() = root_ns->m_this_scope.get();
    auto* root_scope = root_ns->m_this_scope.get();

    // --- 4. Snapshot root scope symbols (for rollback) ---
    unordered_set<const lang_Symbol*> known_symbols;
    root_scope->for_each_defined_symbol(
        [&known_symbols](const lang_Symbol& symbol)
        {
            known_symbols.insert(&symbol);
        });

    // --- 5. Create lexer from source string ---
    // Per-eval VFS path (unique per line) so error rendering can show the
    // exact snippet. Same-file semantics across evals is handled via the
    // session-stable `source_group` token passed below, not via this path.
    char repl_vfs_path[64];
    (void)snprintf(
        repl_vfs_path,
        sizeof(repl_vfs_path),
        "<Repl[%p]:%zu>",
        session,
        session->m_repl_seq_num);

    // Register the current snippet in the VFS so that
    // wo_get_compile_error() can read it back and render the underlined
    // source span. Mirrors wo_load_binary(); enable_modify=true lets each
    // eval overwrite the previous entry in place.
    (void)woort_vfs_create(
        repl_vfs_path, src, strlen(src), /*enable_modify=*/true);

    wo_pstring_t path_pstr = wstring_pool::get_pstr(
        string(WOORT_VFS_SCHEME) + repl_vfs_path);

    auto source_stream = make_unique<istringstream>(
        string(src));

    auto lex = make_unique<lexer>(
        nullopt,
        path_pstr,
        optional<unique_ptr<istream>>(std::move(source_stream)),
        S->m_repl_group_token,
        S->m_debug_level);

    // Inject known imports from prior lines (so stdlib etc. stays visible).
    // Restores the linked-source set, the full import-relationship tree, and
    // the export-import map verbatim, preserving the transitive closure and
    // re-export chains across evals.
    lex->register_imported_sources(
        S->m_linked_script_path_set,
        S->m_who_import_me_map_tree,
        S->m_export_import_map);

    // --- 6. Parse ---
    AstBase* ast_root = nullptr;
    bool is_incomplete = false;

    if (!lex->has_error())
    {
        auto parsed_root = parser::parse_program(*lex, &is_incomplete);
        ast_root = parsed_root.value_or(nullptr);
        lex->drop_macro_vm_and_code_env();
    }

    if (ast_root == nullptr)
    {
        if (is_incomplete)
        {
            // Input is syntactically incomplete — parser hit EOF in a state
            // where EOF is not in the follow set. Wait for more input.
            lex.reset();
            return WO_REPL_INCOMPLETE_INPUT;
        }
    }

    // --- 7. Run compiler pipeline (pass0 -> pass1 -> passir) ---
    if (ast_root == nullptr
        || lc->process(*lex, ast_root) != compile_result::PROCESS_OK)
    {
        if (out_errors)
        {
            lex->realize_pending_diagnose(lc);
            *out_errors = make_compile_errors(std::move(lex));
        }
        else
            lex.reset();

        rollback_new_symbols(root_scope, known_symbols);
        return WO_REPL_COMPILE_ERROR;
    }

    // --- Harvest imports from this line for future lines ---
    // Copy all three structures back before the lexer is dropped. Done only
    // on the success path, so a failed eval does not pollute session state.
    S->m_linked_script_path_set = lex->get_linked_script_paths();
    S->m_who_import_me_map_tree = lex->get_import_relationships();
    S->m_export_import_map = lex->get_export_import_map();

    // On success we can drop the lexer.
    lex.reset();

    // The types of all static slots of this eval, carried-over ones first.
    // Read before finalize(): the compiler does not survive the commit.
    S->m_static_types = lc->m_ircontext.c().static_types();

    // --- 8. Finalize -> CodeEnv ---
    auto cenv_opt = lc->m_ircontext.finalize(lc->m_repl_context);
    if (!cenv_opt.has_value())
    {
        rollback_new_symbols(root_scope, known_symbols);
        return WO_REPL_OUT_OF_MEMORY;
    }
    woort_CodeEnv* const cenv = cenv_opt.value();

    // --- 9. Inject carried-over static values into the new CodeEnv ---
    // Copy the saved snapshot into slots [0..N-1] so that symbols from
    // prior evals find their persisted values.
    if (carry_count > 0)
    {
        // Writing a static slot requires the GC scope.
        const bool locked = woort_GC_sync_marking_lock();

        for (size_t i = 0; i < carry_count; ++i)
            woort_CodeEnv_set_static_value(cenv, (woort_IRStaticIndex)i, &S->m_static_values[i]);

        if (locked)
            woort_GC_sync_marking_unlock();
    }

    // --- 10. Boot the CodeEnv on the session VM ---
    woort_VMRuntime* const last_vm = woort_vm_swap(S->m_vm.value());

    woort_value v;
    woort_VmCallStatus status = WOORT_VM_CALL_STATUS_ABORTED;
    if (!woort_push_reserve(1, &v))
    {
        woort_panic(WOORT_PANIC_STACK_OVERFLOW, "Stack overflow.");
    }
    else
    {
        status = woort_bootup(v, cenv, true);
        woort_pop(1);
    }

    (void)woort_vm_swap(last_vm);

    if (status != WOORT_VM_CALL_STATUS_NORMAL)
    {
        // Runtime panic: the VM's ABORT flag is now sticky.
        // Re-create a new vm to run.
        woort_vm_close(S->m_vm.value());
        woort_vm* const new_vm = woort_vm_create();
        if (new_vm != nullptr)
            S->m_vm.emplace(new_vm);
        else
            S->m_vm.reset();

        woort_codeenv_drop(cenv);
        return WO_REPL_RUNTIME_ERROR;
    }

    // --- Flush buffered REPL echo output ---
    // Bare-expression echoes (AstEchoForREPL) ran through the REPL printer
    // during boot. Deliver them now: invokes the user callback if one was
    // supplied to wo_repl_create, otherwise writes the text to stdout. Done
    // with the session VM already swapped out, so no GC deadlock risk.
    (void)woort_REPLPrinter_flush(S->m_repl_printer.value());

    // --- 11. Snapshot ALL static values from the booted CodeEnv ---
    // Read back every static slot (including newly declared ones) so the
    // full state is available for the next eval. Symbols retain their
    // m_IR_storage across evals — no clearing needed. Reading a slot takes
    // no lock.
    {
        const size_t total = woort_CodeEnv_get_static_storage_count(cenv);

        wo_assert(total == S->m_static_types.size());

        S->m_static_values.resize(total);
        for (size_t i = 0; i < total; ++i)
            woort_CodeEnv_get_static_value(cenv, (woort_IRStaticIndex)i, &S->m_static_values[i]);
    }

    // --- 12. Keep or drop CodeEnv ---
    // Only keep the CodeEnv if this eval introduced new static variables or
    // script functions — those are the sole artifacts that require the
    // CodeEnv's storage (bytecode / static slots) to persist for later evals.
    // Pure expression evaluation produces nothing referenced later, so drop
    // the CodeEnv to avoid unbounded m_cenv_history growth.
    const bool has_new_statics = (S->m_static_values.size() > carry_count);
    const bool has_new_functions =
        !lc->m_repl_context.value()->m_new_emitted_script_functions.empty();

    if (has_new_statics || has_new_functions)
        S->m_cenv_history.push_back(cenv);
    else
        woort_codeenv_drop(cenv);

    ++session->m_repl_seq_num;

    return WO_REPL_OK;
}

#else // WO_DISABLE_COMPILER

// ===================================================================
//  Stub implementations — compiler is disabled, REPL cannot function.
//  wo_repl_create() always fails; callers should handle a NULL session.
// ===================================================================

wo_ReplSession* wo_repl_create_with_debug_level(
    /* OPTIONAL */ woort_REPLPrinter_ResultCallback callback,
    /* OPTIONAL */ void* callback_user_param,
    wo_debug_level debug_level)
{
    (void)callback;
    (void)callback_user_param;
    (void)debug_level;
    return nullptr;
}

wo_ReplSession* wo_repl_create(
    /* OPTIONAL */ woort_REPLPrinter_ResultCallback callback,
    /* OPTIONAL */ void* callback_user_param)
{
    return wo_repl_create_with_debug_level(
        callback, callback_user_param, WO_DEBUG_DEFAULT);
}

void wo_repl_destroy(wo_ReplSession* session)
{
    (void)session;
}

wo_repl_result wo_repl_eval(
    wo_ReplSession* session,
    woort_U8CString src,
    wo_CompileErrors** out_errors)
{
    (void)session;
    (void)src;
    (void)out_errors;
    return WO_REPL_INCOMPLETE_INPUT;
}

#endif // WO_DISABLE_COMPILER
