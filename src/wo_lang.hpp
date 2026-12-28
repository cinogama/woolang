#pragma once

#include "wo_lang_ast.hpp"
#include "wo_ir_compiler.hpp"
#include "wo_repl_context.hpp"
#include "wo_lang_extern_symbol_loader.hpp"

#include <memory>
#include <unordered_map>
#include <set>
#include <variant>
#include <stack>
#include <tuple>

namespace wo
{
    enum class compile_result
    {
        PROCESS_OK,
        PROCESS_FAILED_BUT_PASS_1_OK,
        PROCESS_FAILED_BUT_GRAMMAR_OK,
        PROCESS_FAILED,
    };

#ifndef WO_DISABLE_COMPILER
    struct lang_Namespace;
    struct lang_Scope;
    struct lang_Symbol;

    struct lang_TypeInstance
    {
        struct DeterminedType
        {
            enum base_type
            {
                VOID,
                NOTHING,
                DYNAMIC,
                NIL,
                INTEGER,
                REAL,
                HANDLE,
                BOOLEAN,
                STRING,
                GCHANDLE,
                DICTIONARY,
                MAPPING,
                ARRAY,
                VECTOR,
                TUPLE,
                FUNCTION,
                STRUCT,
                UNION,
            };
            struct ArrayOrVector
            {
                lang_TypeInstance* m_element_type;
            };
            struct DictionaryOrMapping
            {
                lang_TypeInstance* m_key_type;
                lang_TypeInstance* m_value_type;
            };
            struct Tuple
            {
                std::vector<lang_TypeInstance*> m_element_types;
            };
            struct Struct
            {
                struct StructMember
                {
                    ast::AstDeclareAttribue::accessc_attrib
                        m_attrib;
                    int64_t            m_offset;
                    lang_TypeInstance* m_member_type;
                };
                std::unordered_map<wo_pstring_t, StructMember>
                    m_member_types;
            };
            struct Function
            {
                bool                            m_is_variadic;
                std::vector<lang_TypeInstance*>   m_param_types;
                lang_TypeInstance* m_return_type;
            };
            struct Union
            {
                struct UnionMember
                {
                    int64_t               m_label;
                    std::optional<lang_TypeInstance*> m_item_type;
                };
                std::unordered_map<wo_pstring_t, UnionMember> m_union_label;
            };

            union ExternalTypeDescription
            {
                ArrayOrVector* m_array_or_vector;
                DictionaryOrMapping* m_dictionary_or_mapping;
                Tuple* m_tuple;
                Struct* m_struct;
                Function* m_function;
                Union* m_union;
            };

            base_type   m_base_type;
            ExternalTypeDescription m_external_type_description;

            DeterminedType(base_type type, const ExternalTypeDescription& desc);
            ~DeterminedType();

            DeterminedType(const DeterminedType&) = delete;
            DeterminedType& operator=(const DeterminedType&) = delete;

            DeterminedType(DeterminedType&&);
            DeterminedType& operator=(DeterminedType&&);
        };
        enum class TypeCheckResult
        {
            REJECT,
            ACCEPT,
            PENDING,
        };

        lang_Symbol* m_symbol;

        using DeterminedOrMutableType =
            std::variant<std::optional<DeterminedType>, lang_TypeInstance*>;

        // NOTE: DeterminedType means immutable type, lang_TypeInstance* means mutable types.
        DeterminedOrMutableType m_determined_base_type_or_mutable;

        std::optional<std::vector<ast::AstIdentifier::TemplateArgumentInstance>> m_instance_template_arguments;
        std::unordered_map<lang_TypeInstance*, TypeCheckResult> m_LANG_accepted_types;
        std::unordered_map<lang_TypeInstance*, TypeCheckResult> m_LANG_castfrom_types;
        std::unordered_set<lang_TypeInstance*> m_LANG_pending_depend_this;

        lang_TypeInstance(
            lang_Symbol* symbol,
            const std::optional<std::vector<ast::AstIdentifier::TemplateArgumentInstance>>& template_arguments);

        lang_TypeInstance(const lang_TypeInstance&) = delete;
        lang_TypeInstance(lang_TypeInstance&&) = delete;
        lang_TypeInstance& operator=(const lang_TypeInstance&) = delete;
        lang_TypeInstance& operator=(lang_TypeInstance&&) = delete;

        bool is_immutable() const;
        bool is_mutable() const;
        bool is_based_on_void_in_IR() const;
        std::optional<const DeterminedType*> get_determined_type() const;
        bool is_need_to_box_in_IR(woort_BoxValueType* out_type) const;

        void determine_base_type_by_another_type(lang_TypeInstance* immutable_from_type);
        void _update_type_instance_depend_this(const DeterminedType& copy_type);
        void determine_base_type_copy(const DeterminedType& copy_type);
        void determine_base_type_move(DeterminedType&& move_type);
    };
    struct lang_TypeAliasInstance
    {
        lang_Symbol* m_symbol;

        std::optional<std::vector<ast::AstIdentifier::TemplateArgumentInstance>> m_instance_template_arguments;
        std::optional<lang_TypeInstance*> m_determined_type;

        lang_TypeAliasInstance(
            lang_Symbol* symbol,
            const std::optional<std::vector<ast::AstIdentifier::TemplateArgumentInstance>>& template_arguments);
        lang_TypeAliasInstance(const lang_TypeAliasInstance&) = delete;
        lang_TypeAliasInstance(lang_TypeAliasInstance&&) = delete;
        lang_TypeAliasInstance& operator=(const lang_TypeAliasInstance&) = delete;
        lang_TypeAliasInstance& operator=(lang_TypeAliasInstance&&) = delete;
    };
    struct lang_ValueAliasInstance
    {
        lang_Symbol* m_symbol;

        std::optional<std::vector<ast::AstIdentifier::TemplateArgumentInstance>>
            m_instance_template_arguments;

        // The symbol this alias names. Always a value symbol
        // (lang_Symbol::kind::VARIABLE, possibly still a template); never an
        // alias and never a concrete instance.
        lang_Symbol* m_determined_symbol;

        lang_ValueAliasInstance(
            lang_Symbol* symbol,
            const std::optional<std::vector<ast::AstIdentifier::TemplateArgumentInstance>>& template_arguments);
        lang_ValueAliasInstance(const lang_ValueAliasInstance&) = delete;
        lang_ValueAliasInstance(lang_ValueAliasInstance&&) = delete;
        lang_ValueAliasInstance& operator=(const lang_ValueAliasInstance&) = delete;
        lang_ValueAliasInstance& operator=(lang_ValueAliasInstance&&) = delete;
    };
    struct lang_ValueInstance
    {
        /*
            Where a variable keeps its value.
              VALUE     an immutable value: a parameter or a captured value. It is an
                        SSA value, reading it is free.
              VARIABLE  a mutable local: an IRv2 variable.
              GLOBAL    a static slot, addressed by its index so that it stays valid
                        across REPL evals.
        */
        struct Storage
        {
            enum StorageType
            {
                VALUE,
                VARIABLE,
                GLOBAL,
            };

            StorageType m_type;
            union
            {
                const woort_IRv2Value* m_value;
                woort_IRv2Variable* m_variable;
                struct
                {
                    woort_IRStaticIndex m_static_index;

                    // REPL: when true, the static slot holds a GC-heap pvalue pointer
                    // (via MKPVALUE) instead of the raw value. Reads must LOADPVALUE,
                    // writes must STOREPVALUE. This indirection lets closures (FAR
                    // CALL into a prior CodeEnv) share mutable state with the current
                    // REPL CodeEnv through a common heap box.
                    bool m_is_pvalue_indirect;
                };
            };

            // A VALUE storage without a value: a placeholder that is assigned over.
            Storage();
            explicit Storage(const woort_IRv2Value* value);
            explicit Storage(woort_IRv2Variable* variable);
            explicit Storage(woort_IRStaticIndex static_index, bool is_pvalue_indirect);

            Storage(const Storage&) = default;
            Storage(Storage&&) = default;
            Storage& operator = (const Storage&) = default;
            Storage& operator = (Storage&&) = default;
        };

        lang_Symbol* m_symbol;
        bool            m_mutable;

        std::optional<std::vector<ast::AstIdentifier::TemplateArgumentInstance>>
            m_instance_template_arguments;
        std::optional<ast::ConstantValue>
            m_determined_constant_or_function;
        std::optional<lang_TypeInstance*> m_determined_type;

        std::optional<Storage> m_IR_storage;

        void try_determine_function_may_constant(ast::AstValueFunction* func);
        void try_determine_const_value(ast::AstValueBase* init_val);
        void set_const_value(const ast::ConstantValue& init_val);
        void check_and_reset_const_if_func_captured();

        bool IR_need_storage() const;

        lang_ValueInstance(
            bool mutable_,
            lang_Symbol* symbol,
            const std::optional<std::vector<ast::AstIdentifier::TemplateArgumentInstance>>& template_arguments);

        ~lang_ValueInstance();

        lang_ValueInstance(const lang_ValueInstance&) = delete;
        lang_ValueInstance(lang_ValueInstance&&) = delete;
        lang_ValueInstance& operator=(const lang_ValueInstance&) = delete;
        lang_ValueInstance& operator=(lang_ValueInstance&&) = delete;
    };

    struct lang_TemplateAstEvalStateBase
    {
        enum class state
        {
            UNPROCESSED,
            EVALUATING,
            EVALUATED,
            FAILED,
        };
        state               m_state;
        ast::AstBase* m_ast;
        lang_Symbol* m_symbol;
        std::vector<ast::AstIdentifier::TemplateArgumentInstance>
            m_template_arguments;

        std::optional<std::vector<lexer::compiler_message_t>>
            m_failed_error_for_this_instance;

        lang_TemplateAstEvalStateBase(lang_Symbol* symbol, ast::AstBase* ast);

        lang_TemplateAstEvalStateBase(const lang_TemplateAstEvalStateBase&) = delete;
        lang_TemplateAstEvalStateBase(lang_TemplateAstEvalStateBase&&) = delete;
        lang_TemplateAstEvalStateBase& operator=(const lang_TemplateAstEvalStateBase&) = delete;
        lang_TemplateAstEvalStateBase& operator=(lang_TemplateAstEvalStateBase&&) = delete;
    };
    struct lang_TemplateAstEvalStateValue : public lang_TemplateAstEvalStateBase
    {
        std::unique_ptr<lang_ValueInstance> m_value_instance;
        bool m_constant_template_argument_have_unfinished_function;

        lang_TemplateAstEvalStateValue(
            lang_Symbol* symbol,
            ast::AstValueBase* duplicated_ast,
            const std::vector<ast::AstIdentifier::TemplateArgumentInstance>& template_arguments);
    };
    struct lang_TemplateAstEvalStateType : public lang_TemplateAstEvalStateBase
    {
        std::unique_ptr<lang_TypeInstance> m_type_instance;

        lang_TemplateAstEvalStateType(
            lang_Symbol* symbol,
            ast::AstTypeHolder* ast,
            const std::vector<ast::AstIdentifier::TemplateArgumentInstance>& template_arguments);
    };
    struct lang_TemplateAstEvalStateTypeAlias : public lang_TemplateAstEvalStateBase
    {
        std::unique_ptr<lang_TypeAliasInstance> m_type_alias_instance;

        lang_TemplateAstEvalStateTypeAlias(
            lang_Symbol* symbol, ast::AstTypeHolder* ast, const std::vector<ast::AstIdentifier::TemplateArgumentInstance>& template_arguments);
    };
    struct lang_TemplateAstEvalStateValueAlias : public lang_TemplateAstEvalStateBase
    {
        std::unique_ptr<lang_ValueAliasInstance> m_value_alias_instance;

        lang_TemplateAstEvalStateValueAlias(
            lang_Symbol* symbol, ast::AstIdentifier* ast, const std::vector<ast::AstIdentifier::TemplateArgumentInstance>& template_arguments);
    };

    struct lang_Symbol
    {
        enum class kind : uint8_t
        {
            VARIABLE,
            TYPE,
            TYPE_ALIAS,
            VALUE_ALIAS,
        };

        using TemplateArgumentListT = std::vector<
            ast::AstIdentifier::TemplateArgumentInstance>;

        struct TemplateValuePrefab
        {
            lang_Symbol* m_symbol;
            bool m_mutable;
            std::vector<ast::AstTemplateParam*> m_template_params;
            ast::AstValueBase* m_origin_value_ast;

            std::vector<lang_TemplateAstEvalStateValue*> m_finished_instance_list;
            std::map<TemplateArgumentListT, std::unique_ptr<lang_TemplateAstEvalStateValue>>
                m_template_instances;

            TemplateValuePrefab(
                lang_Symbol* symbol,
                bool mutable_,
                ast::AstValueBase* ast,
                const std::vector<ast::AstTemplateParam*>& template_params);

            lang_TemplateAstEvalStateValue* find_or_create_template_instance(
                const TemplateArgumentListT& template_args);

            lang_TemplateAstEvalStateValue* find_or_insert_te(
                const TemplateArgumentListT& template_args);

            TemplateValuePrefab(const TemplateValuePrefab&) = delete;
            TemplateValuePrefab(TemplateValuePrefab&&) = delete;
            TemplateValuePrefab& operator=(const TemplateValuePrefab&) = delete;
            TemplateValuePrefab& operator=(TemplateValuePrefab&&) = delete;

        };
        struct TemplateTypePrefab
        {
            lang_Symbol* m_symbol;
            std::vector<ast::AstTemplateParam*> m_template_params;
            ast::AstTypeHolder* m_origin_value_ast;

            std::map<TemplateArgumentListT, std::unique_ptr<lang_TemplateAstEvalStateType>>
                m_template_instances;

            TemplateTypePrefab(
                lang_Symbol* symbol,
                ast::AstTypeHolder* ast,
                const std::vector<ast::AstTemplateParam*>& template_params);

            lang_TemplateAstEvalStateType* find_or_create_template_instance(
                const TemplateArgumentListT& template_args);

            TemplateTypePrefab(const TemplateTypePrefab&) = delete;
            TemplateTypePrefab(TemplateTypePrefab&&) = delete;
            TemplateTypePrefab& operator=(const TemplateTypePrefab&) = delete;
            TemplateTypePrefab& operator=(TemplateTypePrefab&&) = delete;
        };
        struct TemplateTypeAliasPrefab
        {
            lang_Symbol* m_symbol;
            std::vector<ast::AstTemplateParam*> m_template_params;
            ast::AstTypeHolder* m_origin_value_ast;
            std::map<TemplateArgumentListT, std::unique_ptr<lang_TemplateAstEvalStateTypeAlias>>
                m_template_instances;

            TemplateTypeAliasPrefab(
                lang_Symbol* symbol,
                ast::AstTypeHolder* ast,
                const std::vector<ast::AstTemplateParam*>& template_params);

            lang_TemplateAstEvalStateTypeAlias* find_or_create_template_instance(
                const TemplateArgumentListT& template_args);

            TemplateTypeAliasPrefab(const TemplateTypeAliasPrefab&) = delete;
            TemplateTypeAliasPrefab(TemplateTypeAliasPrefab&&) = delete;
            TemplateTypeAliasPrefab& operator=(const TemplateTypeAliasPrefab&) = delete;
            TemplateTypeAliasPrefab& operator=(TemplateTypeAliasPrefab&&) = delete;
        };
        struct TemplateValueAliasPrefab
        {
            lang_Symbol* m_symbol;
            std::vector<ast::AstTemplateParam*> m_template_params;
            ast::AstIdentifier* m_origin_value_ast;
            std::map<TemplateArgumentListT, std::unique_ptr<lang_TemplateAstEvalStateValueAlias>>
                m_template_instances;

            TemplateValueAliasPrefab(
                lang_Symbol* symbol,
                ast::AstIdentifier* ast,
                const std::vector<ast::AstTemplateParam*>& template_params);

            lang_TemplateAstEvalStateValueAlias* find_or_create_template_instance(
                const TemplateArgumentListT& template_args);

            TemplateValueAliasPrefab(const TemplateValueAliasPrefab&) = delete;
            TemplateValueAliasPrefab(TemplateValueAliasPrefab&&) = delete;
            TemplateValueAliasPrefab& operator=(const TemplateValueAliasPrefab&) = delete;
            TemplateValueAliasPrefab& operator=(TemplateValueAliasPrefab&&) = delete;
        };

        kind                            m_symbol_kind;
        bool                            m_is_template;
        bool                            m_is_global;
        wo_pstring_t                    m_name;
        std::optional<ast::AstDeclareAttribue*>
            m_declare_attribute;
        lang_Scope* m_belongs_to_scope;
        std::optional<ast::AstBase*>    m_symbol_declare_ast;
        std::optional<ast::AstBase::source_location_t>
            m_symbol_declare_location;
        bool                            m_is_builtin;
        size_t                          m_symbol_edge;

        bool                            m_has_been_used; // For variables.

        union
        {
            TemplateTypePrefab* m_template_type_instances;
            TemplateValuePrefab* m_template_value_instances;
            TemplateTypeAliasPrefab* m_template_type_alias_instances;
            TemplateValueAliasPrefab* m_template_value_alias_instances;
            lang_TypeInstance* m_type_instance;
            lang_ValueInstance* m_value_instance;
            lang_TypeAliasInstance* m_type_alias_instance;
            lang_ValueAliasInstance* m_value_alias_instance;
        };

        lang_Symbol(const lang_Symbol&) = delete;
        lang_Symbol(lang_Symbol&&) = delete;
        lang_Symbol& operator=(const lang_Symbol&) = delete;
        lang_Symbol& operator=(lang_Symbol&&) = delete;

        ~lang_Symbol();

        lang_Symbol(
            wo_pstring_t name,
            const std::optional<ast::AstDeclareAttribue*>& attr,
            std::optional<ast::AstBase*> symbol_declare_ast,
            const std::optional<ast::AstBase::source_location_t>& location,
            lang_Scope* scope,
            kind kind,
            bool mutable_variable);
        lang_Symbol(
            wo_pstring_t name,
            const std::optional<ast::AstDeclareAttribue*>& attr,
            std::optional<ast::AstBase*> symbol_declare_ast,
            const std::optional<ast::AstBase::source_location_t>& location,
            lang_Scope* scope,
            ast::AstValueBase* template_value_base,
            const std::vector<ast::AstTemplateParam*>& template_params,
            bool mutable_variable);
        lang_Symbol(
            wo_pstring_t name,
            const std::optional<ast::AstDeclareAttribue*>& attr,
            std::optional<ast::AstBase*> symbol_declare_ast,
            const std::optional<ast::AstBase::source_location_t>& location,
            lang_Scope* scope,
            ast::AstTypeHolder* template_type_base,
            const std::vector<ast::AstTemplateParam*>& template_params,
            bool is_type_alias);
        lang_Symbol(
            wo_pstring_t name,
            const std::optional<ast::AstDeclareAttribue*>& attr,
            std::optional<ast::AstBase*> symbol_declare_ast,
            const std::optional<ast::AstBase::source_location_t>& location,
            lang_Scope* scope,
            ast::AstIdentifier* template_value_alias_base,
            const std::vector<ast::AstTemplateParam*>& template_params);

        bool is_declared_as_static() const;

        // The template parameters; empty for a symbol that is not a template.
        const std::vector<ast::AstTemplateParam*>& template_params() const;
    };

    // A written reference to a (possibly generic) entity, read once its name
    // has been resolved: the symbol the reference denotes, the template
    // arguments written at the reference, and the parameters those arguments
    // do not cover, which are the ones deduction has to supply.
    //
    // Arguments reach a reference from two sides. Written ones (`foo:<int>`)
    // always fill the leading parameters. Deduced ones are appended by a
    // deduction context and cover exactly the parameters the written ones left
    // pending, in parameter order.
    struct lang_TemplateReference
    {
        ast::AstIdentifier* m_identifier;
        lang_Symbol* m_symbol;
        const std::vector<ast::AstTemplateParam*>* m_template_params;
        std::vector<ast::AstIdentifier::TemplateArgumentInstance> m_written_arguments;

        // `identifier` must be resolved and its written arguments evaluated.
        static lang_TemplateReference describe(ast::AstIdentifier* identifier);

        // Parameters not covered by the written arguments. More written
        // arguments than parameters leaves none pending: that is an argument
        // count error for the consumer of the name, not something to deduce.
        std::vector<ast::AstTemplateParam*> pending_params() const;

        // The written arguments followed by the deduced ones.
        std::vector<ast::AstIdentifier::TemplateArgumentInstance> given_arguments() const;

        // Begins deducing the reference: `out_deduced` receives the arguments
        // written at the reference. Returns the parameters the written
        // arguments leave to deduction.
        std::vector<ast::AstTemplateParam*> start_deduction(
            std::unordered_map<wo_pstring_t, ast::AstIdentifier::TemplateArgumentInstance>* out_deduced) const;

        // Makes `arguments` (in parameter order, see
        // LangContext::collect_deduced_arguments) the reference's deduced
        // arguments.
        void append_deduced_arguments(
            const std::vector<ast::AstIdentifier::TemplateArgumentInstance>& arguments) const;
    };

    // All the symbols declared under one name in a scope.
    struct lang_DefinedSymbols
    {
        // The symbol visible to every source group. Mutually exclusive with
        // `m_local_symbols` being non-empty (a name is either non-local or
        // local per file, never both).
        std::optional<std::unique_ptr<lang_Symbol>>
            m_unique_symbol;

        // Symbols whose name visibility is local to their declaring source
        // group (`local`, or no access modifier which defaults to local), one
        // entry per declaring source group, so same-named local symbols from
        // different files coexist. Each is only visible to identifiers of its
        // own source group.
        std::vector<std::unique_ptr<lang_Symbol>>
            m_local_symbols;
    };

    struct lang_Scope
    {
        // Symbol table of this scope: name -> all symbols declared with that
        // name. Names are resolved with `find_defined_symbol`.
        std::unordered_map<wo_pstring_t, lang_DefinedSymbols>
            m_defined_symbols;

        std::vector<std::unique_ptr<lang_Scope>>
            m_sub_scopes;
        std::unordered_set<lang_Namespace*>
            m_declare_used_namespaces;

        std::optional<lang_Scope*> m_parent_scope;
        std::optional<ast::AstBase::source_location_t> m_scope_location;

        lang_Namespace* m_belongs_to_namespace;
        size_t m_visibility_from_edge_for_template_check;

        // Update by pass0/pass1.
        enum class ScopeType
        {
            NORMAL,
            LOOP,
            DEFER,
        };

        std::optional<ast::AstValueFunction*> m_function_instance;
        std::optional<ast::AstScope*> m_scope_instance;
        std::optional<ast::AstLabeled*> m_labeled_instance;
        ScopeType m_scope_type;
        bool m_been_break;

        lang_Scope(const std::optional<lang_Scope*>& parent_scope, lang_Namespace* belongs);

        lang_Scope(const lang_Scope&) = delete;
        lang_Scope(lang_Scope&&) = delete;
        lang_Scope& operator=(const lang_Scope&) = delete;
        lang_Scope& operator=(lang_Scope&&) = delete;

        bool is_namespace_scope() const;

        // Resolve `name` as seen from `source_group`: a local symbol declared
        // by that source group wins, otherwise the non-local symbol is used.
        std::optional<lang_Symbol*> find_defined_symbol(
            wo_pstring_t name, wo_pstring_t source_group) const;

        // Visit every symbol defined directly in this scope, regardless of
        // its visibility. Order is unspecified.
        template <typename Fn>
        void for_each_defined_symbol(Fn&& fn)
        {
            for (auto& symbol_entry : m_defined_symbols)
            {
                lang_DefinedSymbols& defined_symbols = symbol_entry.second;

                if (defined_symbols.m_unique_symbol.has_value())
                    fn(*defined_symbols.m_unique_symbol.value());

                for (auto& local_symbol : defined_symbols.m_local_symbols)
                    fn(*local_symbol);
            }
        }
    };
    struct lang_Namespace
    {
        wo_pstring_t                            m_name;
        std::unordered_map<wo_pstring_t, std::unique_ptr<lang_Namespace>>
            m_sub_namespaces;
        std::unique_ptr<lang_Scope>             m_this_scope;
        std::optional<lang_Namespace*>          m_parent_namespace;
        std::unordered_map<wo_pstring_t, std::unordered_set<lang_Namespace*>>
            m_declare_used_namespaces;

        lang_Namespace(wo_pstring_t name, const std::optional<lang_Namespace*>& parent_namespace);

        lang_Namespace(const lang_Scope&) = delete;
        lang_Namespace(lang_Scope&&) = delete;
        lang_Namespace& operator=(const lang_Scope&) = delete;
        lang_Namespace& operator=(lang_Scope&&) = delete;
    };
    struct lang_Macro
    {
        wo_pstring_t m_name;
        ast::AstBase::source_location_t m_location;

        lang_Macro(const wo::macro& macro_instance);
    };

    // The IRv2 type of the value of a woolang type. void and nothing have no value.
    std::optional<woort_IRv2Type> convert_lang_type_to_irv2(const lang_TypeInstance* type);

    // The same, for the type of a place that holds a value: a parameter, a
    // variable, a static slot, a field. A place of a type that holds no value
    // (void as a template argument) is nil, which is the junk such a value is.
    woort_IRv2Type convert_lang_type_to_irv2_slot(const lang_TypeInstance* type);

    struct BytecodeGenerateContext
    {
        IRCompiler m_ir_compiler;

        // Processing and processed function instances
        std::unordered_set<ast::AstValueFunction*> m_processed_function_instance;
        std::unordered_set<ast::AstValueFunction*> m_being_used_function_instance;

        // Extern library cache, per source-path -> library-name -> library-guard
        rslib_extern_symbols::extern_lib_set m_extern_libs;

        // Mutable context
        /*
            An evaluation request and, once it is fulfilled, its result.

            A processor computes its value (null when the expression has none) and
            hands it to deliver(), which decides where it goes:
              ASSIGN_TO_TARGET                  into the variable or static slot of the request
              GET_RESULT                        back to the upper level, as a value
              IGNORE_RESULT                     nothing is evaluated; only what pass 1 could not fold away
              EXECUTE_ACTION_BUT_IGNORE_RESULT  evaluated, but nobody reads the result
            With m_boxed the upper level wants the result as a DYN value.

            A fulfilled GET_RESULT or ASSIGN_TO_TARGET request is pushed onto
            m_evaled_result_storage, where the upper level takes the results in order.
        */
        struct EvalResult
        {
            enum class Request
            {
                ASSIGN_TO_TARGET,
                GET_RESULT,
                IGNORE_RESULT,
                EXECUTE_ACTION_BUT_IGNORE_RESULT,
            };

            Request m_request;
            bool m_boxed;

            // The assign target, when the request is ASSIGN_TO_TARGET.
            lang_ValueInstance::Storage m_target;
            lang_TypeInstance* m_target_type;

            // The result once delivered: its values, in order. Usually one. A value that
            // stands for several arguments or elements is a spread (see IRCompiler::spread()).
            // Empty when the expression has no value.
            std::vector<const woort_IRv2Value*> m_values;

            // The pdinode used for generate debug info.
            std::optional<ast::AstBase*> m_pdi_node;

            // Expected type for GET_RESULT / boxed requests.
            std::optional<lang_TypeInstance*> m_treat_as_type;

            bool is_ignored() const noexcept
            {
                return m_request == Request::IGNORE_RESULT;
            }

            /*
                Delivers value, a value of type t (of m_treat_as_type when that is set):
                it is presented as that type and boxed when the request asks for it,
                then stored or pushed.
            */
            void deliver(
                BytecodeGenerateContext& ctx,
                /* OPTIONAL */ const woort_IRv2Value* value,
                const lang_TypeInstance* type) noexcept;

            // Delivers values as they are: each stands for itself or for several arguments
            // or elements (a spread).
            void deliver_values(
                BytecodeGenerateContext& ctx,
                std::vector<const woort_IRv2Value*> values) noexcept;
        };
        std::stack<EvalResult> m_eval_result_storage_target;
        std::stack<EvalResult> m_evaled_result_storage;

        struct LoopContent
        {
            std::optional<wo_pstring_t> m_label;
            IRLabel* m_break_label;
            IRLabel* m_continue_label;
        };
        std::vector<LoopContent> m_loop_content_stack;

        // Functions
        IRCompiler& c()
        {
            return m_ir_compiler;
        }
        std::optional<woort_CodeEnv*> finalize(std::optional<REPLContext*> repl_context);

        // Reads a storage: the value itself, the current value of the variable, or
        // the slot (through its pvalue when the slot is indirect).
        const woort_IRv2Value* load_storage(
            const lang_ValueInstance::Storage& storage,
            lang_TypeInstance* type);

        // Writes a storage.
        void store_storage(
            const lang_ValueInstance::Storage& storage,
            const woort_IRv2Value* value);

        void eval_to_assign(
            const lang_ValueInstance::Storage& target,
            lang_TypeInstance* type,
            const std::optional<ast::AstBase*>& pdinode);
        void begin_eval_readonly(lang_TypeInstance* expect_type);

        // The result is wanted as a DYN value.
        void begin_eval_readonly_box();

        void eval_and_ignore();
        void eval_for_upper();
        void eval_for_upper_as_type(lang_TypeInstance* expect_type);
        void eval_for_upper_box();
        void cleanup_for_eval_upper();

        void begin_eval_readonly_if_not_ignore(lang_TypeInstance* expect_type);

        const EvalResult& current_eval_request() const noexcept
        {
            wo_assert(!m_eval_result_storage_target.empty());
            return m_eval_result_storage_target.top();
        }

        void begin_loop_while(ast::AstWhile* ast);
        void begin_loop_for(ast::AstFor* ast);

        void end_loop();

        std::optional<LoopContent*> find_nearest_loop_content_label(
            const std::optional<wo_pstring_t>& label);

        // Pops the result the upper level reads: its one value, null for an expression
        // without one.
        /* OPTIONAL */ const woort_IRv2Value* take_eval_result();

        // Pops the result the upper level reads: all of its values, in order.
        std::vector<const woort_IRv2Value*> take_eval_results();
        void pop_eval_result();

        bool is_eval_result_just_ignored() const noexcept;
        bool upper_need_assign() const noexcept;

        // Apply and assign the value into specify
        void apply_eval_result(const std::function<void(EvalResult&)>& bind_func) noexcept;
        void failed_eval_result() noexcept;

        BytecodeGenerateContext(woort_IRv2DebugLevel debug_level) noexcept;
        BytecodeGenerateContext(const BytecodeGenerateContext&) = delete;
        BytecodeGenerateContext(BytecodeGenerateContext&&) = delete;
        BytecodeGenerateContext& operator=(const BytecodeGenerateContext&) = delete;
        BytecodeGenerateContext& operator=(BytecodeGenerateContext&&) = delete;

        void reset();
    };

    struct LangContext
    {
        // Symbol & definition.
        enum pass_behavior : uint8_t
        {
            UNPROCESSED,            // Not processed yet.

            OKAY,                   // Pop this ast node.
            HOLD,                   // Something need to be done.
            HOLD_BUT_CHILD_FAILED,  // Something need to be done, but child failed.
            FAILED,                 // Error occured.
        };
        static_assert(sizeof(ast::AstBase::finished_state) == sizeof(pass_behavior));

        struct AstNodeWithState
        {
            pass_behavior m_state;
            ast::AstBase* m_ast_node;
            bool m_srcloc_pushed;
#ifndef NDEBUG
            size_t m_lex_error_frame_count;
            size_t m_debug_scope_layer_count;
            lang_Scope* m_debug_entry_scope;
            size_t m_debug_ir_eval_content;
#endif

            AstNodeWithState(ast::AstBase* node);
            AstNodeWithState(pass_behavior state, ast::AstBase* node);

            AstNodeWithState(const AstNodeWithState&) = default;
            AstNodeWithState(AstNodeWithState&&) = default;
            AstNodeWithState& operator=(const AstNodeWithState&) = default;
            AstNodeWithState& operator=(AstNodeWithState&&) = default;
        };
        using PassProcessStackT = std::stack<AstNodeWithState>;
        using PassFunctionT = std::function<
            pass_behavior(LangContext*, lexer&, const AstNodeWithState&, PassProcessStackT&)>;

        class ProcessAstJobs
        {
            using NodeProcesserT = PassFunctionT;
            using TypeNodeProcesserMapping = std::unordered_map<ast::AstBase::node_type_t, NodeProcesserT>;

            TypeNodeProcesserMapping m_node_processer;

        public:
            template<typename T>
            void register_processer(
                ast::AstBase::node_type_t type,
                const std::function<pass_behavior(LangContext*, lexer&, T*, pass_behavior, PassProcessStackT&)> processer)
            {
                static_assert(std::is_base_of<ast::AstBase, T>::value);

                wo_assert(m_node_processer.find(type) == m_node_processer.end());
                m_node_processer.insert(std::make_pair(type,
                    [processer](LangContext* ctx, lexer& lex, const AstNodeWithState& node_state, PassProcessStackT& out_stack)
                    {
                        return processer(ctx, lex, static_cast<T*>(node_state.m_ast_node), node_state.m_state, out_stack);
                    }));
            }
            pass_behavior process_node(
                LangContext* ctx, lexer& lex, const AstNodeWithState& node_state, PassProcessStackT& out_stack);
            bool check_has_processer(
                ast::AstBase::node_type_t nodetype);
        };

        // Node parked by a typing-advance, to be re-driven after the pass1
        // traversal (see m_deferred_checks).
        struct DeferredCheck
        {
            ast::AstBase* m_node;         // Node to re-drive (function or where-constraints).
            lang_Scope* m_function_scope; // Function scope to re-enter first.
        };

        struct OriginTypeHolder
        {
            struct OriginTypeChain
            {
                using TypeIndexChain = std::unordered_map<lang_TypeInstance*, std::unique_ptr<OriginTypeChain>>;

                TypeIndexChain                    m_chain;
                std::optional<lang_TypeInstance*> m_type_instance;

                OriginTypeChain* path(const std::vector<lang_TypeInstance*>& type_path);
                ~OriginTypeChain();
            };
            struct UnionStructTypeIndexChain
            {
                using TypeIndexChain = std::unordered_map<lang_TypeInstance*, std::unique_ptr<UnionStructTypeIndexChain>>;
                using FieldNameIndexChain = std::unordered_map<wo_pstring_t, TypeIndexChain>;
                using AccessIndexChain = std::unordered_map<ast::AstDeclareAttribue::accessc_attrib, FieldNameIndexChain>;

                AccessIndexChain                  m_chain;
                std::optional<lang_TypeInstance*> m_type_instance;

                UnionStructTypeIndexChain* path(
                    const std::vector<std::tuple<ast::AstDeclareAttribue::accessc_attrib, wo_pstring_t, lang_TypeInstance*>>& type_path);
                ~UnionStructTypeIndexChain();
            };

            OriginTypeChain m_array_chain;
            OriginTypeChain m_vector_chain;
            OriginTypeChain m_dictionary_chain;
            OriginTypeChain m_mapping_chain;
            OriginTypeChain m_tuple_chain;
            OriginTypeChain m_function_chain[2];
            UnionStructTypeIndexChain m_union_chain;
            UnionStructTypeIndexChain m_struct_chain;

            struct OriginNoTemplateSymbolAndInstance
            {
                lang_Symbol* m_symbol;
                lang_TypeInstance* m_type_instance;

                OriginNoTemplateSymbolAndInstance() = default;

                OriginNoTemplateSymbolAndInstance(const OriginNoTemplateSymbolAndInstance&) = delete;
                OriginNoTemplateSymbolAndInstance(OriginNoTemplateSymbolAndInstance&&) = delete;
                OriginNoTemplateSymbolAndInstance& operator=(const OriginNoTemplateSymbolAndInstance&) = delete;
                OriginNoTemplateSymbolAndInstance& operator=(OriginNoTemplateSymbolAndInstance&&) = delete;

            };
            OriginNoTemplateSymbolAndInstance   m_void;
            OriginNoTemplateSymbolAndInstance   m_nothing;
            OriginNoTemplateSymbolAndInstance   m_dynamic;

            OriginNoTemplateSymbolAndInstance   m_nil;
            OriginNoTemplateSymbolAndInstance   m_int;
            OriginNoTemplateSymbolAndInstance   m_real;
            OriginNoTemplateSymbolAndInstance   m_handle;
            OriginNoTemplateSymbolAndInstance   m_bool;
            OriginNoTemplateSymbolAndInstance   m_string;
            OriginNoTemplateSymbolAndInstance   m_gchandle;
            OriginNoTemplateSymbolAndInstance   m_char;

            lang_TypeInstance* m_array_dynamic;
            lang_TypeInstance* m_dictionary_dynamic;

            lang_Symbol* m_dictionary;
            lang_Symbol* m_mapping;
            lang_Symbol* m_array;
            lang_Symbol* m_vector;
            lang_Symbol* m_tuple;
            lang_Symbol* m_function;
            lang_Symbol* m_struct;
            lang_Symbol* m_union;

            std::optional<lang_TypeInstance*> create_or_find_origin_type(
                lexer& lex, LangContext* ctx, ast::AstTypeHolder* type_holder);
            lang_TypeInstance* create_or_find_origin_type_by_determined_type(
                const lang_TypeInstance::DeterminedType* determined_type);

            lang_TypeInstance* create_dictionary_type(
                lang_TypeInstance* key_type, lang_TypeInstance* value_type);
            lang_TypeInstance* create_mapping_type(
                lang_TypeInstance* key_type, lang_TypeInstance* value_type);
            lang_TypeInstance* create_array_type(
                lang_TypeInstance* element_type);
            lang_TypeInstance* create_vector_type(
                lang_TypeInstance* element_type);
            lang_TypeInstance* create_tuple_type(
                const std::vector<lang_TypeInstance*>& element_types);
            lang_TypeInstance* create_function_type(
                bool is_variadic, const std::vector<lang_TypeInstance*>& param_types, lang_TypeInstance* return_type);
            lang_TypeInstance* create_struct_type(
                const std::vector<std::tuple<ast::AstDeclareAttribue::accessc_attrib, wo_pstring_t, lang_TypeInstance*>>& member_types);
            lang_TypeInstance* create_union_type(
                const std::vector<std::pair<wo_pstring_t, std::optional<lang_TypeInstance*>>>& member_types);

            OriginTypeHolder() = default;

            OriginTypeHolder(const OriginTypeHolder&) = delete;
            OriginTypeHolder(OriginTypeHolder&&) = delete;
            OriginTypeHolder& operator=(const OriginTypeHolder&) = delete;
            OriginTypeHolder& operator=(OriginTypeHolder&&) = delete;
        };
        OriginTypeHolder                m_origin_types;
        std::unique_ptr<lang_Namespace> m_root_namespace;
        std::stack<lang_Scope*>         m_scope_stack;
        std::unordered_map<lang_TypeInstance*, std::unique_ptr<lang_TypeInstance>>
            m_mutable_type_instance_cache;

        // NOTE: For LSPv2 only.
        std::vector<std::unique_ptr<lang_Macro>> m_macros;

        // Used for make sure template instance will never see the symbol declared after them.
        size_t                          m_created_symbol_edge;

        // Where-constraints / definition remainders parked by a typing-advance:
        // a constraint may reference a template instance whose evaluation needs
        // this very function's type, closing a spurious cycle, so an advance
        // never evaluates where-constraints synchronously (see AstValueVariable
        // pass1). Re-driven by drain_deferred_checks after the pass1 traversal,
        // when every template instance is in a final state.
        std::vector<DeferredCheck>      m_deferred_checks;

        // Depth of active typing-advances (see AstValueVariable pass1).
        size_t                          m_typing_advance_depth;

        // Used for print symbol & type names.
        std::unordered_map<lang_Symbol*, std::string>
            m_symbol_name_cache;
        std::unordered_map<lang_TypeInstance*, std::string>
            m_type_name_cache;
        std::unordered_map<lang_ValueInstance*, std::string>
            m_value_name_cache;
        std::unordered_map<ast::AstValueFunction*, std::string>
            m_function_name_cache;

        // Used for bytecode generation
        BytecodeGenerateContext m_ircontext;

        // REPL context (nullopt in non-REPL mode). When set, provides
        // session-persistent REPL state (prior function bytecode, pvalue-
        // indirect flag).
        std::optional<REPLContext*> m_repl_context;

        static ProcessAstJobs* m_pass0_processers;
        static ProcessAstJobs* m_pass1_processers;
        static ProcessAstJobs* m_passir_A_processers;
        static ProcessAstJobs* m_passir_B_processers;

        LangContext(woort_IRv2DebugLevel debug_level);

        bool anylize_pass(lexer& lex, ast::AstBase* root, const PassFunctionT& pass_function, bool track_srcloc);
        pass_behavior pass_0_process_scope_and_non_local_defination(
            lexer& lex, const AstNodeWithState& node_state, PassProcessStackT& out_stack);
        pass_behavior pass_1_process_basic_type_marking_and_constant_eval(
            lexer& lex, const AstNodeWithState& node_state, PassProcessStackT& out_stack);
        pass_behavior pass_final_A_process_bytecode_generation(
            lexer& lex, const AstNodeWithState& node_state, PassProcessStackT& out_stack);
        pass_behavior pass_final_B_process_bytecode_generation(
            lexer& lex, const AstNodeWithState& node_state, PassProcessStackT& out_stack);
        bool pass_final_value(lexer& lex, ast::AstValueBase* val);

        // Allocate IR storage and emit initializer IR for a single finished
        // template value instance that was not handled by the passir pattern
        // handler (because its pattern-declaration AST is absent from the
        // current eval's tree — the REPL cross-eval case). Returns false on
        // codegen failure. Skips instances that already have IR storage or
        // are not eligible for codegen.
        bool codegen_template_value_instance_if_needed(
            lexer& lex, lang_TemplateAstEvalStateValue* template_instance);

        void walk_through_constant_to_record_function_ast(const ast::ConstantValue& const_value);

        void pass_0_5_register_builtin_types();

        bool drain_deferred_checks(lexer& lex);

        compile_result process(lexer& lex, ast::AstBase* root);

        //////////////////////////////////////

        static void init_lang_processers();
        static void shutdown_lang_processers();

        static void init_pass0();
        static void init_pass1();
        static void init_passir();

        //////////////////////////////////////

#define WO_LANG_PROCESSER_NAME(AST, PASSNAME)\
        _##PASSNAME##_processer_##AST
#define WO_PASS_PROCESSER_IMPL(AST, PASSNAME)\
    LangContext::pass_behavior LangContext::WO_LANG_PROCESSER_NAME(AST, PASSNAME)(  \
        [[maybe_unused]]lexer& lex,                                                 \
        [[maybe_unused]]ast::AST* node,                                             \
        [[maybe_unused]]pass_behavior state,                                        \
        [[maybe_unused]]PassProcessStackT& out_stack)
#define WO_LANG_REGISTER_PROCESSER(AST, NODE_TYPE, PASSNAME)\
    m_##PASSNAME##_processers->register_processer<ast::AST>(\
        NODE_TYPE, &LangContext::WO_LANG_PROCESSER_NAME(AST, PASSNAME))
#define WO_EXCEPT_ERROR(V, VAL)\
    (V == HOLD_BUT_CHILD_FAILED\
        ? FAILED\
        : VAL)

#define WO_CONTINUE_PROCESS(NODE)\
    out_stack.push(NODE)
#define WO_CONTINUE_PROCESS_LIST(LIST)\
    continue_process_childs(LIST, out_stack)

#define WO_ALL_AST_LIST_B\
    WO_AST_MACRO(AstValueBase);\
    WO_AST_MACRO(AstValueNothing);\
    WO_AST_MACRO(AstValueMarkAsMutable);\
    WO_AST_MACRO(AstValueMarkAsImmutable);\
    WO_AST_MACRO(AstValueLiteral);\
    WO_AST_MACRO(AstValueTypeid);\
    WO_AST_MACRO(AstValueTypeCast);\
    WO_AST_MACRO(AstValueDoAsVoid);\
    WO_AST_MACRO(AstValueTypeCheckIs);\
    WO_AST_MACRO(AstValueTypeCheckAssert);\
    WO_AST_MACRO(AstValueVariable);\
    WO_AST_MACRO(AstValueFunctionCall);\
    WO_AST_MACRO(AstValueMayConsiderOperatorOverload);\
    WO_AST_MACRO(AstValueBinaryOperator);\
    WO_AST_MACRO(AstValueUnaryOperator);\
    WO_AST_MACRO(AstValueTribleOperator);\
    WO_AST_MACRO(AstFakeValueUnpack);\
    WO_AST_MACRO(AstValueVariadicArgumentsPack);\
    WO_AST_MACRO(AstValueIndex);\
    WO_AST_MACRO(AstValueFunction);\
    WO_AST_MACRO(AstValueArrayOrVec);\
    WO_AST_MACRO(AstValueDictOrMap);\
    WO_AST_MACRO(AstValueTuple);\
    WO_AST_MACRO(AstValueStruct);\
    WO_AST_MACRO(AstValueAssign);\
    WO_AST_MACRO(AstValueIROpnum);\
    WO_AST_MACRO(AstValueMakeUnion)

#define WO_ALL_AST_LIST_A\
    WO_AST_MACRO(AstList);\
    WO_AST_MACRO(AstDefer);\
    WO_AST_MACRO(AstValueFunctionCall_FakeAstArgumentDeductionContextA);\
    WO_AST_MACRO(AstValueFunctionCall_FakeAstArgumentDeductionContextB);\
    WO_AST_MACRO(AstTemplateConstantTypeCheckInPass1);\
    WO_AST_MACRO(AstDeclareAttribue);\
    WO_AST_MACRO(AstIdentifier);\
    WO_AST_MACRO(AstTemplateArgument);\
    WO_AST_MACRO(AstTemplateParam);\
    WO_AST_MACRO(AstStructFieldDefine);\
    WO_AST_MACRO(AstTypeHolder);\
    WO_AST_MACRO(AstWhereConstraints);\
    WO_AST_MACRO(AstPatternBase);\
    WO_AST_MACRO(AstPatternTakeplace);\
    WO_AST_MACRO(AstPatternSingle);\
    WO_AST_MACRO(AstPatternTuple);\
    WO_AST_MACRO(AstPatternStruct);\
    WO_AST_MACRO(AstPatternUnion);\
    WO_AST_MACRO(AstPatternVariable);\
    WO_AST_MACRO(AstPatternIndex);\
    WO_AST_MACRO(AstVariableDefineItem);\
    WO_AST_MACRO(AstVariableDefines);\
    WO_AST_MACRO(AstFunctionParameterDeclare);\
    WO_AST_MACRO(AstKeyValuePair);\
    WO_AST_MACRO(AstStructFieldValuePair);\
    WO_AST_MACRO(AstStructPatternField);\
    WO_AST_MACRO(AstNamespace);\
    WO_AST_MACRO(AstScope);\
    WO_AST_MACRO(AstMatchCase);\
    WO_AST_MACRO(AstMatch);\
    WO_AST_MACRO(AstIf);\
    WO_AST_MACRO(AstWhile);\
    WO_AST_MACRO(AstFor);\
    WO_AST_MACRO(AstForeach);\
    WO_AST_MACRO(AstBreak);\
    WO_AST_MACRO(AstContinue);\
    WO_AST_MACRO(AstReturn);\
    WO_AST_MACRO(AstLabeled);\
    WO_AST_MACRO(AstTypeDeclare);\
    WO_AST_MACRO(AstAliasTypeDeclare);\
    WO_AST_MACRO(AstAliasValueDeclare);\
    WO_AST_MACRO(AstEnumItem);\
    WO_AST_MACRO(AstEnumDeclare);\
    WO_AST_MACRO(AstUnionItem);\
    WO_AST_MACRO(AstUnionDeclare);\
    WO_AST_MACRO(AstUsingNamespace);\
    WO_AST_MACRO(AstToken);\
    WO_AST_MACRO(AstExternInformation);\
    WO_AST_MACRO(AstNop);\
    WO_AST_MACRO(AstEchoForREPL)

#define WO_ALL_AST_LIST\
    WO_ALL_AST_LIST_A;\
    WO_ALL_AST_LIST_B

#define WO_PASS_PROCESSER(AST, PASSNAME)\
    pass_behavior WO_LANG_PROCESSER_NAME(AST, PASSNAME)(\
        lexer&, ast::AST*, pass_behavior, PassProcessStackT&);

        WO_PASS_PROCESSER(AstList, pass0);
        WO_PASS_PROCESSER(AstScope, pass0);
        WO_PASS_PROCESSER(AstNamespace, pass0);
        WO_PASS_PROCESSER(AstVariableDefines, pass0);
        WO_PASS_PROCESSER(AstVariableDefineItem, pass0);
        WO_PASS_PROCESSER(AstAliasTypeDeclare, pass0);
        WO_PASS_PROCESSER(AstAliasValueDeclare, pass0);
        WO_PASS_PROCESSER(AstTypeDeclare, pass0);
        WO_PASS_PROCESSER(AstEnumDeclare, pass0);
        WO_PASS_PROCESSER(AstUnionDeclare, pass0);
        WO_PASS_PROCESSER(AstUsingNamespace, pass0);
        WO_PASS_PROCESSER(AstEchoForREPL, pass0);

#define WO_AST_MACRO(AST)\
        WO_PASS_PROCESSER(AST, pass1)

        WO_ALL_AST_LIST;

#undef WO_AST_MACRO
#define WO_AST_MACRO(AST)\
        WO_PASS_PROCESSER(AST, passir_A)

        WO_ALL_AST_LIST_A;

#undef WO_AST_MACRO
#define WO_AST_MACRO(AST)\
        WO_PASS_PROCESSER(AST, passir_B)

        WO_ALL_AST_LIST_B;

#undef WO_AST_MACRO

#undef WO_PASS_PROCESSER

        //////////////////////////////////////

        template<typename C>
        void continue_process_childs(const C& ast_list, PassProcessStackT& out_stack)
        {
            const auto r_end = ast_list.rend();
            for (auto it = ast_list.rbegin(); it != r_end; ++it)
                out_stack.push(AstNodeWithState(*it));
        }

        lang_Scope* begin_new_scope(
            const std::optional<ast::AstBase::source_location_t>& location);
        void entry_spcify_scope(lang_Scope* scope);
        void end_last_scope();

        void begin_new_function(ast::AstValueFunction* func_instance);
        void end_last_function();

        bool check_unused_local_variables_in_scope(lexer& lex, lang_Scope* scope);

        bool begin_new_namespace(wo_pstring_t name);
        void entry_spcify_namespace(lang_Namespace* namespace_);
        void end_last_namespace();

        std::optional<lang_Symbol*>
            _search_symbol_from_current_scope(
                lexer& lex,
                ast::AstIdentifier* ident,
                const std::optional<bool*>& out_ambig);
        std::optional<lang_Symbol*>
            find_symbol_in_current_scope(
                lexer& lex,
                ast::AstIdentifier* ident,
                const std::optional<bool*>& out_ambig);

        enum class value_alias_resolve_result
        {
            RESOLVED,
            ADVANCING,
            FAILED,
        };
        // Follow a value-alias chain to a value symbol. A non-template alias
        // whose target has not been resolved yet is advanced on demand (the
        // declaration is pushed onto out_stack); the caller must return HOLD.
        value_alias_resolve_result resolve_value_alias_symbol(
            lexer& lex,
            ast::AstIdentifier* ident,
            lang_Symbol* symbol,
            PassProcessStackT& out_stack,
            lang_Symbol** out_target_symbol);

        template<typename ... ArgTs>
        bool define_symbol_in_current_scope(
            lang_Symbol** out_defined_or_exist_symbol,
            wo_pstring_t name,
            const std::optional<ast::AstDeclareAttribue*>& attr,
            std::optional<ast::AstBase*> symbol_declare_ast,
            const std::optional<ast::AstBase::source_location_t>& src_location,
            ArgTs&&...args)
        {
            auto* current_scope = get_current_scope();

            // A local name in a namespace scope belongs to its declaring
            // source group: other files may declare the same name there. Names
            // without an access modifier default to local, matching the access
            // check. Local symbols still conflict with non-local symbols and
            // with locals of the same file.
            const bool is_local_symbol =
                current_scope->is_namespace_scope()
                && src_location.has_value()
                && (!attr.has_value()
                    || !attr.value()->m_access.has_value()
                    || attr.value()->m_access.value()
                    == ast::AstDeclareAttribue::accessc_attrib::LOCAL);

            wo_assert(!src_location.has_value()
                || src_location.value().source_file != nullptr);

            auto defined_symbols_fnd = current_scope->m_defined_symbols.find(name);

            if (is_local_symbol)
            {
                const wo_pstring_t& source_group =
                    src_location.value().source_group;

                if (defined_symbols_fnd != current_scope->m_defined_symbols.end())
                {
                    lang_DefinedSymbols& defined_symbols =
                        defined_symbols_fnd->second;

                    for (auto& local_symbol : defined_symbols.m_local_symbols)
                    {
                        const auto& declared_location =
                            local_symbol->m_symbol_declare_location;

                        if (declared_location.has_value()
                            && declared_location.value().source_group == source_group)
                        {
                            // Already defined in this source group.
                            *out_defined_or_exist_symbol = local_symbol.get();
                            return false;
                        }
                    }

                    if (defined_symbols.m_unique_symbol.has_value())
                    {
                        // A non-local symbol owns this name.
                        *out_defined_or_exist_symbol =
                            defined_symbols.m_unique_symbol.value().get();
                        return false;
                    }
                }

                auto new_symbol = std::make_unique<lang_Symbol>(
                    name, attr, symbol_declare_ast, src_location, std::forward<ArgTs>(args)...);
                new_symbol->m_symbol_edge = ++m_created_symbol_edge;

                *out_defined_or_exist_symbol = new_symbol.get();
                current_scope->m_defined_symbols[name].m_local_symbols.push_back(
                    std::move(new_symbol));
                return true;
            }

            if (defined_symbols_fnd != current_scope->m_defined_symbols.end())
            {
                lang_DefinedSymbols& defined_symbols =
                    defined_symbols_fnd->second;

                if (defined_symbols.m_unique_symbol.has_value())
                {
                    // Already defined.
                    *out_defined_or_exist_symbol =
                        defined_symbols.m_unique_symbol.value().get();
                    return false;
                }

                // A non-local name is visible to every source group, so it must
                // not collide with any local symbol of this scope either.
                if (!defined_symbols.m_local_symbols.empty())
                {
                    *out_defined_or_exist_symbol =
                        defined_symbols.m_local_symbols.front().get();
                    return false;
                }
            }

            auto new_symbol = std::make_unique<lang_Symbol>(
                name, attr, symbol_declare_ast, src_location, std::forward<ArgTs>(args)...);
            new_symbol->m_symbol_edge = ++m_created_symbol_edge;

            *out_defined_or_exist_symbol = new_symbol.get();
            current_scope->m_defined_symbols[name].m_unique_symbol =
                std::move(new_symbol);
            return true;
        }

        lang_Scope* get_current_scope();
        std::optional<ast::AstValueFunction*> get_current_function();
        std::optional<ast::AstValueFunction*> get_scope_located_function(lang_Scope* scope);
        lang_Namespace* get_current_namespace();

        bool declare_pattern_symbol_pass0_1(
            lexer& lex,
            bool is_pass0,
            const std::optional<ast::AstDeclareAttribue*>& attribute,
            const std::optional<ast::AstBase*>& var_defines,
            ast::AstPatternBase* pattern,
            const std::optional<ast::AstValueBase*>& init_value_only_used_for_template_or_function);
        bool update_pattern_symbol_variable_type_pass1(
            lexer& lex,
            ast::AstPatternBase* pattern,
            const std::optional<std::variant<ast::AstValueBase*, const ast::ConstantValue*>>& init_value,
            // NOTE: If template pattern, init_value_type will not able to be determined.
            // So here is optional.
            const std::optional<lang_TypeInstance*>& init_value_type);
        bool update_instance_storage_and_code_gen_passir(
            lang_ValueInstance* instance,
            const woort_IRv2Value* to_store,
            const std::optional<uint32_t>& member_offset);
        bool update_pattern_storage_and_code_gen_passir(
            lexer& lex,
            ast::AstPatternBase* pattern,
            const woort_IRv2Value* to_store,
            const std::optional<uint32_t>& member_offset);

        // The IRv2 function of a script function, created with its signature on
        // first use so that calls and closures can refer to it before its body is
        // generated. Null for an extern function, for a function of a prior REPL
        // eval, and on failure (the compiler is abandoned then).
        /* OPTIONAL */ woort_IRv2Function* ir_function_of(ast::AstValueFunction* func);

        // A function that captures nothing, as a value: a script function of this
        // compile is a constant closure; where an extern function or a function of
        // a prior REPL eval comes from is decided here too. One that captures
        // needs a closure at every use, see the passir AstValueFunction processor.
        /* OPTIONAL */ const woort_IRv2Value* function_value(ast::AstValueFunction* func);

        // A constant as a value: a scalar is a constant of the back end, a
        // function is function_value(), a struct is built from its fields.
        /* OPTIONAL */ const woort_IRv2Value* constant_value(const ast::ConstantValue& constant);

        // An extern function: its address, and the names a saved binary resolves it by.
        struct ExternFunction
        {
            woort_NativeFunction m_function;
            const char* m_library_name;
            const char* m_symbol_name;
        };
        ExternFunction resolve_extern_function(ast::AstValueFunction* func);

        /*
            The storage of a variable that needs one, and the request its
            initializer is evaluated under. Returns true for a pvalue-indirect
            static (REPL): the box does not exist yet, so the initializer is read
            as a value and end_variable_init() creates the box.
        */
        bool begin_variable_init(
            lang_ValueInstance* instance,
            const std::optional<ast::AstBase*>& pdinode);

        // Consumes the result of the initializer once pass_final_value() returned.
        void end_variable_init(lang_ValueInstance* instance, bool pvalue_boxing);

        lang_TypeInstance* mutable_type(lang_TypeInstance* origin_type);
        lang_TypeInstance* immutable_type(lang_TypeInstance* origin_type);

        bool fast_create_one_template_type_alias_and_constant_in_current_scope(
            wo_pstring_t template_param,
            const ast::AstIdentifier::TemplateArgumentInstance& template_arg);
        bool fast_check_and_create_template_type_alias_and_constant_in_current_scope(
            lexer& lex,
            bool make_instance_for_variable,
            const std::vector<ast::AstTemplateParam*>& template_params,
            const std::vector<ast::AstIdentifier::TemplateArgumentInstance>& template_args,
            std::optional<ast::AstTemplateConstantTypeCheckInPass1*> template_checker);

        std::optional<lang_TemplateAstEvalStateBase*> begin_eval_template_ast(
            lexer& lex,
            ast::AstBase* node,
            lang_Symbol* templating_symbol,
            lang_Symbol::TemplateArgumentListT&& template_arguments,
            PassProcessStackT& out_stack,
            bool* out_continue_process_flag);

        void finish_eval_template_ast(
            lexer& lex, lang_TemplateAstEvalStateBase* template_eval_instance);

        void failed_eval_template_ast(
            lexer& lex, ast::AstBase* node, lang_TemplateAstEvalStateBase* template_eval_instance);

        //////////////////////////////////////

        bool check_is_type_can_cast_from_dynamic(lang_TypeInstance* aimtype);

        bool check_is_need_runtime_type_check(
            lang_TypeInstance* aimtype, 
            lang_TypeInstance* srctype);

        lang_TypeInstance::TypeCheckResult is_type_accepted(
            lexer& lex,
            ast::AstBase* node,
            lang_TypeInstance* accepter,
            lang_TypeInstance* provider);
        lang_TypeInstance::TypeCheckResult check_cast_able(
            lexer& lex,
            ast::AstBase* node,
            lang_TypeInstance* aimtype,
            lang_TypeInstance* srctype);

        struct TypeMixtureResult
        {
            enum action
            {
                REJECT,
                ACCEPT,
                TEMPLATE_NORMAL,
                TEMPLATE_MUTABLE,
            };
            action                          m_state;
            lang_TypeInstance* m_result;
            lang_TemplateAstEvalStateType* m_template_instance;
        };

        TypeMixtureResult easy_mixture_types(
            lexer& lex,
            ast::AstBase* node,
            lang_TypeInstance* atype,
            lang_TypeInstance* btype,
            PassProcessStackT& out_stack);

        std::string _get_scope_name(lang_Scope* scope);
        std::string _get_symbol_name(lang_Symbol* scope);
        std::string _get_type_name(lang_TypeInstance* scope);
        std::string _get_value_name(lang_ValueInstance* scope);
        std::string _get_function_name(ast::AstValueFunction* func);

        const char* get_symbol_name(lang_Symbol* symbol);
        const char* get_type_name(lang_TypeInstance* type);
        const char* get_value_name(lang_ValueInstance* val);
        const char* get_function_name(ast::AstValueFunction* func);
        std::string get_constant_str(const ast::ConstantValue& val);

        // Template argument deduction: unify a declared parameter type, the
        // "formal", with the type of what is passed for it. A formal is an
        // unevaluated type holder in which template parameters appear by name.
        //
        // `pending_template_params` are the parameters left to deduction and
        // the determined-arguments map the arguments determined so far. The
        // map must already hold the arguments written at the reference (see
        // lang_TemplateReference::start_deduction): a parameter found there
        // counts as determined and constrains nothing, and whether what is
        // passed fits it is checked once the template is instantiated.
        bool template_argument_deduction_from_constant(
            lexer& lex,
            const std::vector<ast::AstTemplateParam*>& template_params,
            const std::vector<ast::AstTemplateParam*>& pending_template_params,
            std::unordered_map<wo_pstring_t, ast::AstIdentifier::TemplateArgumentInstance>* inout_determined_template_arg_pair);

        bool template_arguments_deduction_extraction_with_type(
            lexer& lex,
            const ast::AstTypeHolder* accept_type_formal,
            lang_TypeInstance* applying_type_instance,
            const std::vector<ast::AstTemplateParam*>& pending_template_params,
            std::unordered_map<wo_pstring_t, ast::AstIdentifier::TemplateArgumentInstance>* out_determined_template_arg_pair);
        bool template_arguments_deduction_extraction_with_constant(
            ast::AstValueBase* accept_constant_formal,
            lang_TypeInstance* applying_type_instance,
            const ast::ConstantValue& constant_instance,
            const std::vector<ast::AstTemplateParam*>& pending_template_params,
            std::unordered_map<wo_pstring_t, ast::AstIdentifier::TemplateArgumentInstance>* out_determined_template_arg_pair);

        bool template_arguments_deduction_extraction_with_formal(
            lexer& lex,
            const ast::AstTemplateArgument* accept_template_param_formal,
            const ast::AstIdentifier::TemplateArgumentInstance& applying_template_argument_instance,
            const std::vector<ast::AstTemplateParam*>& pending_template_params,
            std::unordered_map<wo_pstring_t, ast::AstIdentifier::TemplateArgumentInstance>* out_determined_template_arg_pair);

        void template_function_deduction_extraction_with_complete_type(
            lexer& lex,
            ast::AstValueFunction* function_define,
            const std::vector<std::optional<lang_TypeInstance*>>& argument_types,
            const std::optional<lang_TypeInstance*>& return_type,
            const std::vector<ast::AstTemplateParam*>& pending_template_params,
            std::unordered_map<wo_pstring_t, ast::AstIdentifier::TemplateArgumentInstance>* out_determined_template_arg_pair
        );

        ////////////////////////////////////////////////////////////////
        // Diagnose helpers for failed template argument deduction.
        //
        // When err_not_all_template_argument_determined is about to be
        // raised, these helpers explain WHY a pending template parameter
        // cannot be deduced: they re-walk the (declared parameter type,
        // given argument type) pairs and report the deepest structural
        // mismatch that blocks the deduction.
        ////////////////////////////////////////////////////////////////

        // Reconstruct a readable type name from a declared(AST) type, e.g.
        // `()=> array<T>`, `(int, string)`, `struct{a: int}`.
        std::string get_type_holder_display_name(const ast::AstTypeHolder* type_holder);

        struct TemplateDeductionMismatchReason
        {
            // Where the mismatch happens, e.g. u8"返回类型" / u8"第 1 个参数".
            std::string m_position;
            // Display name of the declared(expect) type at that position.
            std::string m_expected;
            // Name of the actual(given) type at that position.
            std::string m_actual;
        };

        // Compare a declared formal type with an actual type instance the
        // same way template_arguments_deduction_extraction_with_type does,
        // but instead of extracting template arguments it locates the first
        // structural mismatch whose formal subtree still involves pending
        // template parameters (only such mismatches block deduction; the
        // others are reported by regular type checking). Read-only: it
        // never records errors nor resolves symbols by itself.
        std::optional<TemplateDeductionMismatchReason> explain_type_mismatch_blocking_template_deduction(
            const ast::AstTypeHolder* accept_type_formal,
            lang_TypeInstance* applying_type_instance,
            const std::vector<ast::AstTemplateParam*>& pending_template_params,
            const std::string& where_prefix);

        // One (declared parameter, given argument) pair a pending template
        // parameter could be deduced from. m_argument is nullopt when no
        // corresponding argument was supplied.
        struct TemplateDeductionSite
        {
            std::string m_site_label;        // e.g. u8"参数 0 (`item`)" / u8"字段 `data`"
            const ast::AstTypeHolder* m_formal_type;
            std::optional<ast::AstValueBase*> m_argument;
        };

        // Attach detailed infom-level reasons to the pending(un-deducible)
        // template parameters of a failed deduction. Call it right before/
        // after raising err_not_all_template_argument_determined.
        void report_template_deduction_failure_details(
            lexer& lex,
            ast::AstBase* fallback_node,
            const std::vector<ast::AstTemplateParam*>& pending_template_params,
            const std::vector<TemplateDeductionSite>& deduction_sites);

        bool check_type_may_dependence_template_parameters(
            const ast::AstTypeHolder* accept_template_argument_formal,
            const std::vector<ast::AstTemplateParam*>& pending_template_params);
        bool check_constant_may_dependence_template_parameters(
            const ast::AstValueBase* accept_template_argument_formal,
            const std::vector<ast::AstTemplateParam*>& pending_template_params);
        bool check_formal_may_dependence_template_parameters(
            const ast::AstTemplateArgument* accept_template_argument_formal,
            const std::vector<ast::AstTemplateParam*>& pending_template_params);

        ast::AstValueBase* get_marked_origin_value_node(ast::AstValueBase* node);

        // The arguments deduced for `params`, in parameter order. A parameter
        // without a deduced argument goes to `out_missing` when given.
        static std::vector<ast::AstIdentifier::TemplateArgumentInstance> collect_deduced_arguments(
            const std::vector<ast::AstTemplateParam*>& params,
            const std::unordered_map<wo_pstring_t, ast::AstIdentifier::TemplateArgumentInstance>& deduced,
            std::vector<ast::AstTemplateParam*>* out_missing);

        // What a value or type used where template arguments may be deduced
        // still needs before it can be evaluated.
        enum class template_deduction_need
        {
            NONE,       // Nothing to deduce; evaluate it as written.
            NEEDED,     // Parameters are pending; the caller deduces them first.
            PENDING,    // Its name is being resolved: work was pushed, HOLD.
        };

        // Resolves the name of `target`, a variable or an anonymous function,
        // and tells whether its template parameters still need deduction.
        //
        // Resolving a name may need pass work (following a value alias can
        // instantiate a template alias or advance a forward declaration), so
        // the identifier is driven through the pass rather than looked up. The
        // name is therefore fully resolved before any decision reads it, and
        // how many arguments it was given is not judged here: deduction gets
        // its chance first, the consumer of the name judges last.
        template_deduction_need prepare_value_template_deduction(
            ast::AstValueBase* target, PassProcessStackT& out_stack);
        // The same for a struct type, which may be deduced from member values.
        template_deduction_need prepare_struct_type_template_deduction(
            ast::AstTypeHolder* target, PassProcessStackT& out_stack);

        // Judges the arguments given at a resolved reference against its
        // symbol. Runs where the reference is consumed, after deduction had its
        // chance, and reports on the identifier.
        //   A non-template type alias may still be given arguments: they
        //   refill the type it names (see AstTypeHolder).
        bool check_template_arguments_presence(
            lexer& lex, const lang_TemplateReference& reference, bool allow_alias_refill);

        void using_namespace_declare_for_current_scope(ast::AstUsingNamespace* using_namespace);
        void append_using_namespace_for_current_scope(const std::unordered_set<lang_Namespace*>& using_namespaces, wo_pstring_t source);
        void _collect_failed_template_instance(lexer& lex, ast::AstBase* node, lang_TemplateAstEvalStateBase* inst);
        std::string _format_template_argument_list(lang_TemplateAstEvalStateBase* inst);
        std::string _format_template_instance_name(lang_TemplateAstEvalStateBase* inst);
        void report_template_instance_dependency_chain(
            lexer& lex, PassProcessStackT& out_stack, lang_TemplateAstEvalStateBase* recursing_inst);

        lang_ValueInstance* check_and_update_captured_varibale_in_current_scope(
            ast::AstValueVariable* ref_from_variable,
            lang_ValueInstance* variable_instance);

        // What a permission check is about. The kind selects which
        // declaration's permission is consulted (a symbol's name visibility,
        // a type's constructibility, or a struct field's visibility) and
        // which diagnostic is reported when the use is denied.
        enum class access_check_kind
        {
            SYMBOL,         // Referring to a declared name.
            CONSTRUCT,      // `as T` cast or `T{...}` struct literal.
            STRUCT_FIELD,   // Reading/writing a struct field.
        };

        bool check_symbol_is_imported(
            lexer& lex,
            ast::AstBase* node,
            lang_Symbol* symbol_instance,
            wo_pstring_t path);

        // Shared implementation of the permission checks below. `access` is
        // the permission declared by `declaring_symbol`; `path` and the
        // current namespace describe the use site. Only the declaration
        // written at the use site is ever passed here: resolving an alias
        // must not turn into an access check of the alias's target.
        bool check_access_is_allowed(
            lexer& lex,
            ast::AstBase* node,
            access_check_kind kind,
            ast::AstDeclareAttribue::accessc_attrib access,
            lang_Symbol* declaring_symbol,
            wo_pstring_t field_name,
            wo_pstring_t path,
            bool need_import_check);

        bool check_symbol_is_reachable_in_current_scope(
            lexer& lex,
            ast::AstBase* node,
            lang_Symbol* symbol_instance,
            wo_pstring_t path,
            bool need_import_check);

        bool check_type_is_constructible_in_current_scope(
            lexer& lex,
            ast::AstBase* node,
            lang_Symbol* symbol_instance,
            wo_pstring_t path,
            bool need_import_check);

        bool check_struct_field_is_reachable_in_current_scope(
            lexer& lex,
            ast::AstBase* node,
            lang_Symbol* struct_type_inst,
            ast::AstDeclareAttribue::accessc_attrib attrib,
            wo_pstring_t field_name,
            wo_pstring_t path);

        bool /* is invalid */ collect_defers_from_current_scope_to(
            std::optional<lang_Scope*> to_scope,
            const std::optional<std::vector<ast::AstBase*>*>& out_collect_result_may_null);

        std::optional<lang_Scope*> get_loop_scope_by_label_may_nullopt(
            const std::optional<wo_pstring_t>& label);

        static ast::AstScope::LANG_end_state check_node_type_and_get_end_state(ast::AstBase* node);
    };
#endif
}
