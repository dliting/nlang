namespace {

using namespace generation;

//v0.16.34 sec1: whether an obligation's support reaches a term minted
//without content evidence (a read after a call refreshed the row away).
//The support is the predicate, the asserted path decisions, and the
//definition chains current at capture — variable → value edges. The
//precision unit is the obligation: an unused unevidenced read taints
//nothing, a claim built on it reports Unknown, never a false alarm.
bool Unevidenced(const ProofPlan& plan, TermId predicate,
                 const std::vector<Decision>& path,
                 const std::vector<Definition>& definitions)
{
    std::unordered_map<TermId, TermId> edges;
    for (const auto& def : definitions) edges.emplace(def.variable, def.value);
    std::vector<TermId> work{predicate};
    for (const auto& decision : path) work.push_back(decision.condition);
    std::unordered_set<TermId> seen;
    while (!work.empty()) {
        const auto cur = work.back();
        work.pop_back();
        if (!seen.insert(cur).second) continue;
        if (plan.unevidenced.count(cur)) return true;
        const auto edge = edges.find(cur);
        if (edge != edges.end()) work.push_back(edge->second);
        const auto& expr = plan.terms.at(cur).expression;
        if (auto* op = std::get_if<Operation>(&expr)) {
            work.push_back(op->left);
            if (op->right) work.push_back(*op->right);
        } else if (auto* cast = std::get_if<Conversion>(&expr)) {
            work.push_back(cast->operand);
        } else if (auto* sel = std::get_if<If>(&expr)) {
            work.push_back(sel->condition);
            work.push_back(sel->thenTerm);
            work.push_back(sel->elseTerm);
        }
    }
    return false;
}

//v0.16.34 sec1: whether a term's tree reaches another term — the evidence
//classifier for reference write-backs asks it of ensure predicates.
bool Mentions(const ProofPlan& plan, TermId root, TermId sought)
{
    std::vector<TermId> work{root};
    std::unordered_set<TermId> seen{root};
    while (!work.empty()) {
        const auto cur = work.back();
        work.pop_back();
        if (cur == sought) return true;
        const auto& expr = plan.terms.at(cur).expression;
        if (auto* op = std::get_if<Operation>(&expr)) {
            work.push_back(op->left);
            if (op->right) work.push_back(*op->right);
        } else if (auto* cast = std::get_if<Conversion>(&expr)) {
            work.push_back(cast->operand);
        } else if (auto* sel = std::get_if<If>(&expr)) {
            work.push_back(sel->condition);
            work.push_back(sel->thenTerm);
            work.push_back(sel->elseTerm);
        }
    }
    return false;
}

struct Generator {
    const SnFunction& function;
    Limits limits;
    CallSession* calls = nullptr;
    const SnFunction* inherited = nullptr;
    const SnClassDecl* receiver = nullptr;
    ProofPlan plan;
    std::unordered_set<const SnField*> fieldWrites;
    Store entry;
    Arrays arrays;
    TermId nextContents = 0;
    //v0.16.34 sec1: object field rows — a class field's content map keyed
    //by object reference, and the minted reference numerals.
    std::unordered_map<const SnField*, TermId> fieldGenerations;
    std::size_t nextObject = 0;
    //v0.16.34 sec1: content generations with modeled evidence — a creation
    //fill, a seed, or a store chain. A read from a generation outside this
    //set has no evidence (a call refreshed the row away); it taints the
    //path so the honest answer is Unknown, never a false counterexample.
    std::unordered_set<TermId> evidenced;
    LoopEdges* loop = nullptr;
    //v0.16.34 sec3: a switch is breakable scope — break inside a case
    //jumps past the switch (out of it, not out of the enclosing loop),
    //while continue still routes to the loop's back edge.
    LoopEdges* brk = nullptr;
    Handler* handler = nullptr;
    std::unordered_set<const SyntaxNode*> expanding;
    std::unordered_map<const SnField*, std::size_t> declarations, versions;
    std::size_t paths = 1;
    std::size_t snapshots = 0;
    std::size_t nextDeclaration = 0;

    //v0.16.34 sec1: an unmodeled string operation (concatenation, order
    //comparison) yields a fresh abstract symbol and taints the path
    //WITHOUT a diagnostic — obligations past it report Unknown (无法判定),
    //not Unsupported.
    TermId Abstract(State& state, const SyntaxNode& node)
    {
        state.tainted = true;
        return Add(node, NK_String, Domain::Machine,
            Symbol{nextDeclaration++, 0, "<string>", Source(node)});
    }

    TermId Add(const SyntaxNode& node, NodeKind type, Domain domain, Expression value)
    {
        if (plan.terms.size() >= limits.terms)
            Reject(node, "verification term limit reached");
        plan.terms.push_back({Source(node), type, domain, std::move(value)});
        return plan.terms.size() - 1;
    }

    void ReserveSnapshot(const State& state, const SyntaxNode& node)
    {
        //Bound the aggregate size of snapshots, not just expression count.
        snapshots += 1 + state.path.size() + state.definitions.size();
        if (snapshots > limits.terms)
            Reject(node, "verification snapshot limit reached");
    }

    TermId Arithmetic(State& state, const SyntaxNode& node, NodeKind type,
                      Domain domain, Operation operation)
    {
        const auto id = Add(node, type, domain, operation);
        const auto op = operation.op;
        if (domain == Domain::Machine && (op == Op::OP_Add || op == Op::OP_Sub ||
            op == Op::OP_Mul || op == Op::OP_Neg || op == Op::OP_Div)) {
            ReserveSnapshot(state, node);
            plan.ranges.push_back({Source(node), state.path, state.definitions, id,
                state.tainted || Unevidenced(plan, id, state.path, state.definitions)});
        }
        return id;
    }

    void GoalAt(State& state, GoalKind kind, const SyntaxNode& node,
                TermId predicate, std::optional<Site> exit = {})
    {
        ReserveSnapshot(state, node);
        plan.goals.push_back({kind, Source(node), exit, state.path,
            state.definitions, predicate, {},
            state.tainted || Unevidenced(plan, predicate, state.path, state.definitions)});
    }

    TermId Declare(State& state, const SnField& field, const SyntaxNode& node,
                   bool formal = false)
    {
        //Params take the DeclareArray path before this; an array-typed
        //field here is a local (v0.16.34 sec1 routes those in Step) or a
        //reference form, both rejected. A reference FORMAL is different:
        //v0.16.34 sec1 binds it as an abstract input — the callee knows
        //only the declared shape, the caller owes the evidence. Ref
        //storage in locals and fields stays unsupported.
        if ((field.ContainFlags(NF_Ref) && !formal) || field.IsArrayType())
            Reject(node, "reference and array storage is unsupported");
        auto [found, inserted] = declarations.emplace(&field, nextDeclaration);
        if (inserted) ++nextDeclaration;
        const auto id = found->second;
        const auto type = Scalar(node, field.EvalDataType());
        auto symbol = Add(node, type, Domain::Machine, Symbol{id, 0, field.Name(), Source(field)});
        state.current[&field] = symbol;
        //v0.16.34 sec4: a string value's length face exists from binding —
        //the nonnegative invariant rides the whole function's paths.
        if (type == NK_String) StringLengthRow(*this, state, node, symbol);
        return symbol;
    }

    TermId Bind(State& state, SnIdentifierExpr& expr, Domain domain,
                std::optional<TermId> result)
    {
        TermId id;
        if (result && (expr.Field() == &function || (inherited && expr.Field() == inherited))) {
            id = *result;
        } else {
            const auto& store = state.current;
            auto it = store.find(expr.Field());
            if (it == store.end()) Reject(expr, "unbound or nonlocal value", "unbound_scalar");
            id = it->second;
        }
        const NodeKind type = plan.terms.at(id).type;
        if (domain == Domain::Mathematical && type != NK_Bool)
            return Add(expr, type, domain, Conversion{id});
        return id;
    }

    TermId Binary(State& state, SnBinaryExpr& expr, Domain domain,
                  std::optional<TermId> result)
    {
        const auto op = expr.Op();
        if (auto test = NullComparison(*this, state, expr)) return *test;
        const auto left = Read(state, *expr.Left(), domain, result);
        std::optional<TermId> right;
        const bool guarded = op == Op::OP_LogicalAnd || op == Op::OP_LogicalOr;
        const auto guardIndex = state.path.size();
        if (guarded)
            state.path.push_back({left, op == Op::OP_LogicalAnd, Source(*expr.Left())});
        if (expr.Right()) right = Read(state, *expr.Right(), domain, result);
        if (guarded) {
            //Right-hand safety conditions apply only when the operand ran.
            state.path.erase(state.path.begin() + guardIndex);
            if (state.path.size() > guardIndex) {
                const auto skipped = op == Op::OP_LogicalOr ? left :
                    Add(expr, NK_Bool, Domain::Machine, Operation{Op::OP_LogicalNot, left, {}});
                for (auto i = guardIndex; i < state.path.size(); ++i) {
                    auto& decision = state.path[i];
                    decision.condition = Add(expr, NK_Bool, Domain::Machine,
                        Operation{Op::OP_LogicalOr, skipped, decision.condition});
                }
            }
        }
        //v0.16.34 sec2: the divisor fault is a body-level fact — machine
        //division carries it. A clause divides totally on the proof side;
        //a false clause at a divisor of zero simply fails the obligation
        //that carries it, so no separate fault goal is manufactured here.
        if (domain == Domain::Machine && (op == Op::OP_Div || op == Op::OP_Mod))
            Divisor(state, expr, *right);
        if (op == Op::OP_Shl || op == Op::OP_Shr)
            Reject(expr, "shift semantics are unsupported");
        //v0.16.34 sec1: opaque values — strings and object references —
        //carry modeled evidence only through equality and difference; every
        //other operator on them is unmodeled and answers abstract.
        const bool refOperands =
            Opaque(plan.terms[left].type) ||
            (right && Opaque(plan.terms.at(*right).type));
        if (refOperands && op != Op::OP_Equal && op != Op::OP_NotEqual)
            return Abstract(state, expr);
        NodeKind type = NK_Bool;
        if (domain == Domain::Machine)
            type = Scalar(expr, expr.EvalDataType());
        else if (op == Op::OP_Add || op == Op::OP_Sub || op == Op::OP_Neg ||
                 op == Op::OP_Mul || op == Op::OP_Div || op == Op::OP_Mod)
            type = plan.terms[left].type;
        return Arithmetic(state, expr, type, domain, Operation{op, left, right});
    }

    void Divisor(State& state, SyntaxNode& node, TermId divisor)
    {
        const auto type = plan.terms[divisor].type;
        auto zero = Add(node, type, Domain::Machine, Literal{"0"});
        auto predicate = Add(node, NK_Bool, Domain::Machine,
            Operation{Op::OP_NotEqual, divisor, zero});
        Fault(*this, state, node, GoalKind::NonzeroDivisor, predicate,
              FaultSource::DivByZero);
    }

    std::optional<TermId> Invoke(State& state, SnInvokeExpr& call)
    {
        if (state.guard) Reject(call, "mutex receiver cannot call unverified functions");
        //v0.16.34 sec3: calls compose inside loop bodies. The summary the
        //guard once demanded is the call path itself — contents and field
        //rows refresh on evidence, formals restore, and the caller loop's
        //termination is its own @decreases measure, untouched by the
        //callee. A callee with no summary surface still answers Unknown
        //below, never silently green.
        //v0.16.34 sec1: param arrays keep the aliasing reject; owned local
        //arrays only lose their contents generation across a call. Observed
        //object field rows lose theirs the same way — a call could store
        //through any alias, so no claim survives it on evidence.
        for (const auto& [field, array] : arrays)
            if (!array.owned)
                Reject(call, "calls may invalidate stable array contents");
        if (!arrays.empty() || !fieldGenerations.empty())
            RefreshElements(*this, state);
        //v0.16.34 sec4: a call can add or remove through any list alias
        //it reaches, so every list row's evidence dies here — claims past
        //the call answer Unknown, never a stale count.
        for (auto& [_, row] : plan.listLengths) plan.unevidenced.insert(row);
        auto* fn = call.Callee();
        if (limits.nvm && HasReceiverFields(state))
            Reject(call, "NVM call entry may invalidate receiver fields");
        //v0.16.34 sec1: a constructor call creates an object — a fresh
        //reference with its fields proven from the inlined creation body.
        //v0.16.34 sec4: a native List creation mints an opaque value whose
        //length face starts at zero — the modeled container, not an object.
        if (call.CtorClass()) {
            if (call.CtorClass()->Name() == "List") {
                if (call.Params().begin() != call.Params().end())
                    Reject(call, "expected a parameterless list creation");
                return MintListCreation(*this, call);
            }
            return CreateObject(*this, state, call);
        }
        //No resolved callee and no lambda under the call's name: the call
        //goes through a func-typed local or field (delegates_tour.n — the
        //default sweep of v0.16.32 sec2 walked main() into this shape and
        //the missing guard order dereferenced null). Rejecting here keeps
        //the shape an honest 未能检查完; every callee below is non-null.
        if (!fn) {
            auto callback = state.callbacks.find(call.Field());
            if (callback != state.callbacks.end() && callback->second)
                return InlineClosure(*this, state, call, *callback->second);
            Reject(call, "expected a direct call to a local function with a body");
        }
        //v2.37 (0.16.31 design §3): a body-less face with an attached
        //contract surface calls as a trusted face — an imported stub
        //carries the loader-verified summary's clauses; a local native
        //declaration's annotations are the project's own claim. The
        //caller's requires obligations are checked, its ensures assumed,
        //no body needed. No attached surface → unknown call, never a
        //guessed verdict. (Import stubs do not stamp NF_Native — only
        //local native decls carry it — so both shapes answer the same
        //body-less predicate.)
        const bool bodyless = !fn->Body();
        const bool trustedFace = bodyless && !fn->Contracts().empty();
        if (!calls || call.CalleeExpr() || !dynamic_cast<const SnNamespace*>(fn->Parent()) ||
            (fn->ContainFlags(NF_Native) && !trustedFace) ||
            (bodyless && !trustedFace))
            Reject(call, "expected a direct call to a local function with a body");
        bool expand = fn->IsGenericDeclaration();
        for (auto& formal : fn->Params()) expand |= FunctionValue(formal);
        //A body with no contract surface is a proof to walk, not an
        //assumption to invent: falling through to clause consumption would
        //bind a fresh unconstrained result symbol and turn correct callers
        //defective. Inline the statements; InlineBody reports honestly when
        //the body is beyond a single expression.
        expand = expand || (fn->Body() && fn->Contracts().empty());
        if (expand) {
            //Generic/value-formal trusted faces have no batch-1 summary
            //surface: a generic stub's clauses bind against placeholder
            //types the consumer never resolved — refusing outranks a
            //mis-verified contract term.
            if (!fn->Body())
                Reject(call, "a generic imported call has no trusted contract surface");
            return InlineBody(*this, state, call, *fn);
        }
        auto args = Arguments(*this, state, call, *fn);
        Dependency(*this, state, call, *fn, args);
        std::optional<TermId> result;
        if (fn->EvalDataType() && fn->EvalDataType()->Kind() != NK_Void) {
            const auto type = Scalar(call, fn->EvalDataType());
            result = Add(call, type, Domain::Machine,
                Symbol{nextDeclaration++, 0, fn->Name(), Source(*fn)});
            args.emplace(fn, *result);
        }
        //v2.37 (0.16.31 design §4): the proof rests on this face's clauses
        //without proving them — record the dependency so the report names
        //what was assumed, per call site, with the clause texts consumed.
        {
            TrustedDependency trusted;
            trusted.site = Source(call);
            trusted.callee = TargetKey(*fn);
            for (const auto& clause : fn->Contracts()) {
                if (clause->AssertionMode() == SnAssertStmt::Mode::Requires)
                    trusted.requires.push_back(clause->ToString());
                else if (clause->AssertionMode() == SnAssertStmt::Mode::Ensures)
                    trusted.ensures.push_back(clause->ToString());
            }
            plan.trustedDependencies.push_back(std::move(trusted));
        }
        //Bind the callee clauses in the caller's current path, with no access
        //to caller locals. The solver checks prerequisites before later goals.
        //v0.16.34 sec1: a reference argument aliases the caller's variable.
        //Capture slot and pre-call value now — requires below still binds
        //the pre-call term.
        struct RefWrite { const SnField* slot; const SnField* formal; TermId pre; };
        std::vector<RefWrite> refs;
        auto capture = [&](const SnField& formal, SnExpression* arg)
        {
            if (!formal.ContainFlags(NF_Ref) || !arg ||
                arg->Kind() != NK_IdentifierExpr) return;
            auto* slot = static_cast<SnIdentifierExpr*>(arg)->Field();
            const auto it = slot ? state.current.find(slot) : state.current.end();
            if (it != state.current.end()) refs.push_back({slot, &formal, it->second});
        };
        if (call.Bindings().empty()) {
            auto formal = fn->Params().begin();
            for (auto& arg : call.Params()) {
                if (formal == fn->Params().end()) break;
                capture(*formal, arg.Kind() == NK_NamedArgExpr ?
                    static_cast<SnNamedArgExpr&>(arg).Inner() : &arg);
                ++formal;
            }
        } else {
            for (const auto& binding : call.Bindings())
                if (binding.pFormal) capture(*binding.pFormal, binding.pCallerExpr);
        }
        state.current.swap(args);
        for (const auto& clause : fn->Contracts()) {
            if (clause->AssertionMode() != SnAssertStmt::Mode::Requires) continue;
            auto pred = Read(state, *clause->Cond(), Domain::Mathematical);
            GoalAt(state, GoalKind::CallPrecondition, call, pred);
            plan.goals.back().clause = Source(*clause);
        }
        //Mint the post-call value of each captured reference: the callee
        //wrote through the alias, so the caller's variable continues at a
        //fresh version with no definition edge. Ensures below binds the
        //fresh term; a clause that constrains it is the caller's evidence
        //(the face was proven on its own), an unconstrained one is
        //unevidenced — claims on it answer Unknown, never a counterexample.
        std::vector<std::pair<TermId, const SnField*>> writes;
        std::vector<TermId> fresh;
        for (const auto& ref : refs) {
            auto symbol = std::get<Symbol>(plan.terms.at(ref.pre).expression);
            symbol.version = ++versions[ref.slot];
            const auto id = Add(call, plan.terms.at(ref.pre).type, Domain::Machine,
                std::move(symbol));
            state.current[ref.formal] = id;
            fresh.push_back(id);
            writes.push_back({id, ref.slot});
        }
        std::vector<TermId> ensurePreds;
        for (const auto& clause : fn->Contracts()) {
            if (clause->AssertionMode() != SnAssertStmt::Mode::Ensures) continue;
            auto pred = Read(state, *clause->Cond(), Domain::Mathematical);
            ensurePreds.push_back(pred);
            state.path.push_back({pred, true, Source(*clause)});
        }
        for (auto id : fresh) {
            bool constrained = false;
            for (auto pred : ensurePreds)
                constrained = constrained || Mentions(plan, pred, id);
            if (!constrained) plan.unevidenced.insert(id);
        }
        state.current.swap(args);
        //Rebind the caller's variables: the write-back the callee performed
        //is the only fact this side holds about the new versions.
        for (const auto& write : writes) state.current[write.second] = write.first;
        return result;
    }

    TermId Read(State& state, SnExpression& expr, Domain domain = Domain::Machine,
                std::optional<TermId> result = {})
    {
        //The expression entry is the one place an unsupported operand turns
        //into a poisoned path: report once per clean path, keep going with a
        //fresh unconstrained symbol, and let later obligations become Unknown.
        try {
            switch (expr.Kind()) {
            case NK_MemberExpr: {
                auto& member = static_cast<SnMemberExpr&>(expr);
                //v0.16.34 sec1: an enum member constant is its int value.
                if (auto* field = member.Field();
                    field && field->Kind() == NK_EnumMember)
                    return EnumConstant(*this, member, field, domain);
                if (domain == Domain::Machine && QualifiedCall(member))
                    return Read(state, *member.Inner(), domain, result);
                //v0.16.34 sec1: a field read through a bound object routes
                //to its row. `this` with no object under construction
                //stays empty here — the method receiver resolves in the
                //scalar regime below.
                if (auto* inner = member.Inner(); inner && inner->Field() &&
                    inner->Field()->Kind() == NK_ClassField)
                    if (auto object = ObjectRef(*this, state, member.Outer()))
                        return FieldRead(*this, state, member,
                            inner->Field(), *object, domain);
                if (inherited && IsReceiver(*member.Outer(), &state)) {
                    auto* field = ReceiverField(member, &state);
                    auto it = state.current.find(field);
                    if (it == state.current.end()) Reject(expr, "unavailable receiver field");
                    return it->second;
                }
                //v0.16.34 sec4: contracted string faces consume as clause
                //interfaces; their runtime range faults stay model facts.
                //The result channel forwards so a postcondition's
                //result.length() binds the returned value. Every other
                //member call falls to the array length arm.
                if (auto face = StringListFace(*this, state, member, domain, result))
                    return *face;
                return Length(*this, state, member, domain);
            }
            case NK_SubscriptExpr:
                return Element(*this, state, static_cast<SnSubscriptExpr&>(expr), domain);
            case NK_InvokeExpr: {
                if (domain != Domain::Machine) {
                    //v0.16.34 sec2: the clause checker bound a pure contract
                    //call; inline the body it approved. Other name-carrying
                    //reads stay on the observation face.
                    if (auto* pure = static_cast<SnInvokeExpr&>(expr).Callee())
                        return PureContractCall(*this, state,
                            static_cast<SnInvokeExpr&>(expr), *pure, domain);
                    return Observe(*this, state, static_cast<SnInvokeExpr&>(expr));
                }
                auto value = Invoke(state, static_cast<SnInvokeExpr&>(expr));
                if (!value) Reject(expr, "void call used as value");
                return *value;
            }
            case NK_IdentifierExpr:
                return Bind(state, static_cast<SnIdentifierExpr&>(expr), domain, result);
            case NK_NewExpr: {
                //v0.16.34 sec4: the direct-init spelling `T x = T(args);`
                //decomposes to a new-expression, not an invoke. The List
                //face mints the same modeled container as the invoke
                //spelling; every other creation keeps the honest reject.
                auto& fresh = static_cast<SnNewExpr&>(expr);
                if (fresh.ClassDecl() && fresh.ClassDecl()->Name() == "List") {
                    for (auto& arg : fresh.Args())
                        if (&arg != fresh.ClassName())
                            Reject(fresh, "expected a parameterless list creation");
                    return MintListCreation(*this, fresh);
                }
                Reject(expr, "unsupported creation expression");
            }
            case NK_LiteralExpr:
                return Constant(*this, static_cast<SnLiteralExpr&>(expr), domain);
            case NK_BinaryExpr:
                return Binary(state, static_cast<SnBinaryExpr&>(expr), domain, result);
            case NK_CastExpr: case NK_AsExpr: {
                auto* inner = expr.Kind() == NK_CastExpr ?
                    static_cast<SnCastExpr&>(expr).Source() : static_cast<SnAsExpr&>(expr).Operand();
                const auto operand = Read(state, *inner);
                return Add(expr, Scalar(expr, expr.EvalDataType()), domain, Conversion{operand});
            }
            default:
                Reject(expr, "unsupported expression in verification");
            }
        } catch (const Diagnostic& error) {
            if (!state.tainted) {
                Diagnostic reported = error;
                reported.property = "expression";
                plan.diagnostics.push_back(std::move(reported));
            }
            state.tainted = true;
            auto kind = expr.EvalDataType() ? expr.EvalDataType()->Kind() : NK_Int32;
            if (kind != NK_Bool && !PrimKindIsInteger(kind)) kind = NK_Int32;
            return Add(expr, kind, Domain::Machine,
                Symbol{nextDeclaration++, 0, "<unsupported>", Source(expr)});
        }
        return Add(expr, NK_Int32, Domain::Machine, Literal{"0"}); //unreachable
    }

    template<class Assignment>
    void Assign(State& state, Assignment& stmt)
    {
        //v0.16.34 sec1: a store through a bound object routes to its field
        //row. `this` with no object under construction stays empty here —
        //the method receiver keeps its scalar regime below.
        if (auto* member = dynamic_cast<SnMemberExpr*>(stmt.Left()))
            if (auto object = ObjectRef(*this, state, member->Outer()))
                return StoreField(*this, state, stmt, ObjectField(*member), *object);
        auto* field = AssignedField(*stmt.Left(), inherited && !loop ? &state : nullptr);
        //v0.16.34 sec1: creation, literal binding or aliasing for a locally
        //owned array; param arrays keep the NVM alias flow below.
        if (auto found = arrays.find(field);
            found != arrays.end() && found->second.owned) {
            if (!std::is_same_v<Assignment, SnAssignStmt> || loop)
                Reject(stmt, "expected a single array creation or alias");
            if (auto* creation = dynamic_cast<SnNewArrayExpr*>(stmt.Right()))
                return CreateArray(*this, state, *field, stmt,
                    {Read(state, *creation->Size())});
            if (auto* literal = dynamic_cast<SnInitListExpr*>(stmt.Right())) {
                if (!SnInitListExpr::IsBracketForm(literal))
                    Reject(stmt, "expected a bracket array literal");
                auto& entries = literal->Entries();
                if (entries.empty()) Reject(stmt, "expected a non-empty array literal");
                //Rank rides the first entry: an int is a rank-1 literal, a
                //nested bracket literal is a rank-2 one. Rectangularity is
                //part of the type, every row must match the first width.
                const bool rank2 = entries.begin()->pValue->Kind() == NK_InitListExpr;
                std::vector<TermId> dims;
                std::vector<std::pair<std::size_t, TermId>> pins;
                if (!rank2) {
                    dims.push_back(Add(stmt, NK_Int32, Domain::Machine,
                        Literal{std::to_string(entries.size())}));
                    std::size_t position = 0;
                    for (auto& entry : entries) {
                        auto value = Read(state, *entry.pValue);
                        if (plan.terms.at(value).type != NK_Int32)
                            Reject(stmt, "expected an int element");
                        pins.emplace_back(position++, value);
                    }
                } else {
                    std::size_t rows = 0, cols = 0;
                    for (auto& entry : entries) {
                        auto* row = dynamic_cast<SnInitListExpr*>(entry.pValue);
                        if (!row || !SnInitListExpr::IsBracketForm(row))
                            Reject(stmt, "expected a rectangular bracket array literal");
                        if (rows == 0) cols = row->Entries().size();
                        else if (row->Entries().size() != cols)
                            Reject(stmt, "expected a rectangular bracket array literal");
                        ++rows;
                    }
                    dims.push_back(Add(stmt, NK_Int32, Domain::Machine,
                        Literal{std::to_string(rows)}));
                    dims.push_back(Add(stmt, NK_Int32, Domain::Machine,
                        Literal{std::to_string(cols)}));
                    std::size_t row = 0;
                    for (auto& entry : entries) {
                        auto& cells = static_cast<SnInitListExpr*>(entry.pValue)->Entries();
                        for (std::size_t col = 0; col < cells.size(); ++col) {
                            auto value = Read(state, *cells[col].pValue);
                            if (plan.terms.at(value).type != NK_Int32)
                                Reject(stmt, "expected an int element");
                            pins.emplace_back(row * cols + col, value);
                        }
                        ++row;
                    }
                }
                CreateArray(*this, state, *field, stmt, dims);
                for (auto& [flat, value] : pins) {
                    auto index = Add(stmt, NK_Int32, Domain::Machine,
                        Literal{std::to_string(flat)});
                    plan.pins.push_back({arrays.at(field).generation, index, value});
                }
                return;
            }
            //`int[n]` / `int[n, m]` lower to a subscript whose base
            //resolved as a TYPE (SnSubscriptExpr::NewArrayElem); the index
            //children are the dimension sizes.
            if (auto* sized = dynamic_cast<SnSubscriptExpr*>(stmt.Right())) {
                if (!sized->NewArrayElem() || sized->Indices().empty() ||
                    sized->Indices().size() > 2)
                    Reject(stmt, "expected a rank-1 or rank-2 int array creation");
                std::vector<TermId> dims;
                for (auto* index : sized->Indices())
                    dims.push_back(Read(state, *index));
                return CreateArray(*this, state, *field, stmt, dims);
            }
            auto* key = ArrayKey(state, stmt.Right());
            if (!arrays.count(key)) Reject(stmt, "expected an array creation or alias");
            //An alias binding demotes the provisional local slot: a param
            //root returns the caller-visible NVM flow, a local root shares
            //the creator's contents. The provisional entry must go, or
            //refresh would invalidate it as an independent array.
            arrays.erase(field);
            state.arrayAliases[field] = key;
            return;
        }
        auto alias = state.arrayAliases.find(field);
        if (alias != state.arrayAliases.end()) {
            auto* key = ArrayKey(state, stmt.Right());
            if (loop || alias->second || !arrays.count(key) || !std::is_same_v<Assignment, SnAssignStmt>)
                Reject(stmt, "expected a single array alias binding");
            alias->second = key;
            return;
        }
        if (MutexWrite(state, field, *stmt.Right(), std::is_same_v<Assignment, SnAssignStmt>)) return;
        if (state.guard && field && field->Kind() == NK_ClassField) fieldWrites.insert(field);
        if (!loop && BindAlias(state, field, *stmt.Right())) return;
        if (!loop && state.callbacks.count(field)) {
            state.callbacks[field] = Closure(state, *stmt.Right());
            return;
        }
        auto it = state.current.find(field);
        if (it == state.current.end()) Reject(stmt, "nonlocal assignment");
        const auto type = plan.terms[it->second].type;
        std::optional<TermId> input;
        if constexpr (std::is_same_v<Assignment, SnAssignStmt>) {
            if (type == NK_Bool && dynamic_cast<const SnLocalVar*>(field))
                input = IoInput(*this, state, *stmt.Right());
        }
        auto value = input ? *input : Read(state, *stmt.Right());
        if (plan.terms[value].type != type)
            Reject(stmt, "unsupported implicit assignment conversion");
        if constexpr (std::is_same_v<Assignment, SnCompoundAssignStmt>) {
            const auto op = stmt.Op();
            if (type != NK_Int32 || (op != Op::OP_Add && op != Op::OP_Sub &&
                op != Op::OP_Mul && op != Op::OP_Div && op != Op::OP_Mod))
                Reject(stmt, "unsupported compound assignment");
            if (op == Op::OP_Div || op == Op::OP_Mod) Divisor(state, stmt, value);
            value = Arithmetic(state, stmt, type, Domain::Machine, Operation{op, it->second, value});
        }
        auto symbol = std::get<Symbol>(plan.terms[it->second].expression);
        symbol.version = ++versions[field];
        it->second = Add(stmt, type, Domain::Machine, std::move(symbol));
        state.definitions.push_back({it->second, value});
        TransferRows(plan, value, it->second);
    }

    void Return(State& state, const SyntaxNode& site, std::optional<TermId> result)
    {
        //The path ends here. Postconditions refer to the entry parameters.
        MutexExit(state, site);
        Invariants(*this, state, false);
        RestoreParameters(state, entry);
        for (const auto& clause : (inherited ? *inherited : function).Contracts()) {
            if (clause->AssertionMode() != SnAssertStmt::Mode::Ensures) continue;
            auto predicate = Read(state, *clause->Cond(), Domain::Mathematical, result);
            GoalAt(state, GoalKind::Postcondition, *clause, predicate, Source(site));
        }
    }

    //v0.16.34 sec3: an integer switch reasons per branch. The emission
    //gives each case body an implicit exit — no fall-through — and labels
    //match first-wins, so an arm runs under its equality with every
    //earlier label unmatched. Labels read in the machine domain; the
    //other families (string, float, enum) stay outside the modeled face
    //and answer Unknown through the unsupported-statement reject.
    void Switch(State state, SnSwitchStmt& stmt, States& out)
    {
        const auto* type = stmt.Cond()->EvalDataType();
        const auto kind = type ? type->Kind() : NK_Void;
        const auto index = ScalarPrimIndexOf(kind);
        if (index < 0 || !PrimCategoryIsInteger(kScalarPrims[index].category))
            Reject(stmt, "switch discriminant is outside the modeled families");
        const auto disc = Read(state, *stmt.Cond());
        TermId matched = 0;
        bool anyLabel = false;
        States arms;
        LoopEdges exits;
        auto* outer = brk;
        brk = &exits;
        for (auto* clause : stmt.Cases()) {
            TermId hit = 0;
            bool any = false;
            for (auto* label : clause->Labels()) {
                const auto value = Read(state, *label);
                auto equal = Add(*label, NK_Bool, Domain::Machine,
                    Operation{Op::OP_Equal, disc, value});
                hit = any ? Add(*label, NK_Bool, Domain::Machine,
                    Operation{Op::OP_LogicalOr, hit, equal}) : equal;
                any = true;
            }
            if (!any) Reject(*clause, "expected a case label");
            auto taken = hit;
            if (anyLabel) {
                const auto fresh = Add(stmt, NK_Bool, Domain::Machine,
                    Operation{Op::OP_LogicalAnd, hit,
                        Add(stmt, NK_Bool, Domain::Machine,
                            Operation{Op::OP_LogicalNot, matched, {}})});
                taken = fresh;
            }
            State arm = state;
            arm.path.push_back({taken, true, Source(*clause)});
            Step(std::move(arm), *clause->Body(), arms);
            matched = anyLabel ? Add(stmt, NK_Bool, Domain::Machine,
                Operation{Op::OP_LogicalOr, matched, hit}) : hit;
            anyLabel = true;
        }
        if (stmt.Default()) {
            State arm = state;
            if (anyLabel)
                arm.path.push_back({Add(stmt, NK_Bool, Domain::Machine,
                    Operation{Op::OP_LogicalNot, matched, {}}), true,
                    Source(*stmt.Default())});
            Step(std::move(arm), *stmt.Default(), arms);
        }
        brk = outer;
        for (auto& exit : exits.exits) arms.push_back(std::move(exit));
        for (auto& arm : arms) out.push_back(std::move(arm));
    }

    //v0.16.34 sec3: foreach expands by its enumeration shape — the VM's
    //own indexed lowering. Over a literal length the count is exact: the
    //walk steps the body once per element with the index as a numeral,
    //continue folding into the next round and break leaving the loop.
    //A symbolic length carries no summary for the accumulated values, so
    //that shape stays an honest unknown instead of a one-round guess.
    void Foreach(State head, SnForeachStmt& stmt, States& out)
    {
        if (head.guard) Reject(stmt, "loops in mutex classes require a lock invariant");
        const auto& array = Lookup(arrays, head, stmt.Iterable());
        if (array.dims.size() != 1)
            Reject(stmt, "expected a rank-1 array iteration");
        auto* var = stmt.VarLocal();
        if (!var || !var->EvalDataType() || var->EvalDataType()->Kind() != NK_Int32)
            Reject(stmt, "expected an int loop variable");
        const auto& dimTerm = plan.terms.at(array.dims[0]);
        const auto literal = std::get_if<Literal>(&dimTerm.expression);
        if (!literal)
            Reject(stmt, "expected a literal-length array iteration");
        std::size_t count = 0;
        try {
            count = static_cast<std::size_t>(std::stoull(literal->decimal));
        } catch (const std::logic_error&) {
            Reject(stmt, "expected a numeral array length");
        }
        States active;
        active.push_back(std::move(head));
        States breaks;
        for (std::size_t i = 0; i < count && !active.empty(); ++i) {
            if (++paths > limits.paths)
                Reject(stmt, "verification path limit reached");
            const auto k = Add(stmt, NK_Int32, Domain::Machine,
                Literal{std::to_string(i)});
            const auto value = Input(*this, stmt, NK_Int32, array.name + "[read]");
            if (!evidenced.count(array.generation)) plan.unevidenced.insert(value);
            plan.reads.push_back({array.generation, k, value});
            for (auto& one : active) one.current[var] = value;
            LoopEdges edges;
            auto* outerLoop = loop;
            auto* outerBreak = brk;
            loop = &edges;
            brk = nullptr;
            States stepped;
            for (auto& one : std::exchange(active, {}))
                Step(std::move(one), *stmt.Body(), stepped);
            loop = outerLoop;
            brk = outerBreak;
            //continue waits for the next round; break leaves the loop.
            for (auto& back : edges.backs) stepped.push_back(std::move(back));
            for (auto& exit : edges.exits) breaks.push_back(std::move(exit));
            active = std::move(stepped);
        }
        for (auto& one : active) out.push_back(std::move(one));
        for (auto& exit : breaks) out.push_back(std::move(exit));
        for (auto& state : out) {
            state.current.erase(var);
            state.arrayAliases.erase(var);
            state.receiverAliases.erase(var);
            state.callbacks.erase(var);
        }
    }

    void Step(State state, SnStatement& stmt, States& out)
    {
        switch (stmt.Kind()) {
        case NK_TryStmt:
            ProtectedBlock(*this, std::move(state), static_cast<SnTryStmt&>(stmt), out);
            return;
        case NK_ThrowStmt:
            if (limits.nvm && HasReceiverFields(state) && !state.held)
                Reject(stmt, "NVM exception construction may invalidate receiver fields");
            Transfer(*this, {std::move(state), &stmt, {}, ExceptionClass(static_cast<SnThrowStmt&>(stmt))});
            return;
        case NK_BreakStmt: case NK_ContinueStmt:
            Transfer(*this, {std::move(state), &stmt, {}, nullptr});
            return;
        case NK_Paragraph:
            Block(std::move(state), static_cast<SnParagraph&>(stmt), out);
            return;
        case NK_IfStmt:
            Branch(*this, std::move(state), static_cast<SnIfStmt&>(stmt), out);
            return;
        case NK_SwitchStmt:
            Switch(std::move(state), static_cast<SnSwitchStmt&>(stmt), out);
            return;
        case NK_ForeachStmt:
            Foreach(std::move(state), static_cast<SnForeachStmt&>(stmt), out);
            return;
        case NK_ReturnStmt: {
            std::optional<TermId> result;
            if (auto* value = static_cast<SnReturnStmt&>(stmt).Result()) result = Read(state, *value);
            Transfer(*this, {std::move(state), &stmt, result, nullptr});
            return;
        }
        case NK_LocalDeclStmt:
            for (const auto& decl : static_cast<SnLocalDeclStmt&>(stmt).Decls()) {
                if (!decl.pNode) Reject(stmt, "unbound local");
                //v0.16.34 sec1: a non-ref local array registers as owned;
                //the creation assignment below fills length and contents.
                if (!loop && decl.pNode->IsArrayType() && !decl.pNode->ContainFlags(NF_Ref)) {
                    DeclareLocalArray(*this, state, *decl.pNode,
                        decl.pNode->EvalDataType());
                    continue;
                }
                if (limits.nvm && !loop && decl.pNode->IsArrayType() && !arrays.empty()) {
                    state.arrayAliases.emplace(decl.pNode.get(), nullptr);
                    continue;
                }
                if (!loop && FunctionValue(*decl.pNode)) {
                    state.callbacks[decl.pNode.get()] = nullptr;
                    continue;
                }
                if (inherited && !loop && decl.pNode->EvalDataType() == function.Parent()) {
                    state.receiverAliases[decl.pNode.get()] = false;
                    continue;
                }
                auto id = Declare(state, *decl.pNode, stmt);
                //Initializers have been lowered to following assignments
                //by the resolver (ResolveInitDeclarator detaches them);
                //the zero definition stands until that assignment runs.
                auto zero = Add(stmt, plan.terms[id].type, Domain::Machine, Literal{"0"});
                state.definitions.push_back({id, zero});
            }
            break;
        case NK_InvokeStmt:
            CallStatement(*this, state, static_cast<SnInvokeStmt&>(stmt));
            break;
        case NK_CompoundAssignStmt:
            Assign(state, static_cast<SnCompoundAssignStmt&>(stmt));
            break;
        case NK_SubscriptAssignStmt:
            StoreElement(*this, state, static_cast<SnSubscriptAssignStmt&>(stmt));
            break;
        case NK_AssignStmt:
            Assign(state, static_cast<SnAssignStmt&>(stmt));
            break;
        case NK_AssertStmt: {
            auto& check = static_cast<SnAssertStmt&>(stmt);
            const bool spec = check.IsVerification();
            auto predicate = Read(state, *check.Cond(), spec ? Domain::Mathematical : Domain::Machine);
            if (spec)
                GoalAt(state, GoalKind::Assertion, stmt, predicate);
            else
                Fault(*this, state, stmt, GoalKind::RuntimeAssert,
                      predicate, FaultSource::RuntimeAssert);
            break;
        }
        default: Reject(stmt, "unsupported statement in verification", "unsupported_statement");
        }
        out.push_back(std::move(state));
    }

    void Block(State state, SnParagraph& block, States& out)
    {
        States active;
        active.push_back(std::move(state));
        std::vector<const SnField*> locals;
        LoopSpec spec;
        for (auto& stmt : block.Statements()) {
            if (active.empty()) break;
            if (spec.Collect(stmt)) continue;
            //v0.16.34 sec3: for loops carry the same annotation face.
            if (!spec.invariants.empty() && stmt.Kind() != NK_WhileStmt &&
                stmt.Kind() != NK_ForStmt)
                Reject(stmt, "loop annotation requires a loop statement");
            if (stmt.Kind() == NK_LocalDeclStmt)
                for (auto& decl : static_cast<SnLocalDeclStmt&>(stmt).Decls())
                    locals.push_back(decl.pNode.get());
            States next;
            for (auto& current : active) {
                //The statement entry is the choke point: a rejected construct
                //discards the partial states of this statement and continues
                //with the pre-statement state poisoned. A diagnostic already
                //reported from its expression is not repeated.
                State backup = current;
                const auto mark = next.size();
                const auto reported = plan.diagnostics.size();
                try {
                    if (stmt.Kind() == NK_WhileStmt) {
                        auto& loop = static_cast<SnWhileStmt&>(stmt);
                        CheckLoop(*this, std::move(current), spec, next, loop,
                            *loop.Cond(), *loop.Body(), nullptr);
                    } else if (stmt.Kind() == NK_ForStmt) {
                        CheckFor(*this, std::move(current),
                            static_cast<SnForStmt&>(stmt), spec, next);
                    } else
                        Step(std::move(current), stmt, next);
                } catch (const Diagnostic& error) {
                    next.resize(mark);
                    if (!backup.tainted && plan.diagnostics.size() == reported) {
                        Diagnostic item = error;
                        item.property = "statement";
                        plan.diagnostics.push_back(std::move(item));
                    }
                    backup.tainted = true;
                    next.push_back(std::move(backup));
                }
            }
            spec = {};
            active = std::move(next);
        }
        for (auto& current : active) {
            for (auto* local : locals) { current.arrayAliases.erase(local); current.current.erase(local); current.receiverAliases.erase(local); current.callbacks.erase(local); }
            out.push_back(std::move(current));
        }
    }

    ProofPlan Run()
    {
        try {
            //v0.16.34 sec1: a reference formal is an abstract input now, so
            //a ref-carrying function has a provable value-semantics body.
            if (!function.Body())
                Reject(function, "expected a function body with value semantics");
            State state;
            for (auto& param : function.Params()) {
                if (param.IsArrayType()) DeclareArray(*this, state, param);
                else plan.inputs.push_back(Declare(state, param, param, true));
            }
            if (inherited) {
                if (inherited != &function) BindInterface(*this, state, *inherited);
                ReceiverInputs(*this, state);
            }
            entry = state.current;
            Invariants(*this, state, true);
            for (const auto& clause : (inherited ? *inherited : function).Contracts())
                if (clause->AssertionMode() == SnAssertStmt::Mode::Requires)
                    plan.preconditions.push_back({Source(*clause), Read(state, *clause->Cond(), Domain::Mathematical)});
            plan.entryUnknown = state.tainted;
            States exits;
            Block(std::move(state), *function.Body(), exits);
            for (auto& exit : exits) {
                if (function.EvalDataType() && function.EvalDataType()->Kind() != NK_Void)
                    Reject(function, "non-void fallthrough");
                Return(exit, *function.Body(), {});
            }
            return std::move(plan);
        } catch (const Diagnostic& error) {
            if (plan.diagnostics.empty()) {
                Diagnostic item = error;
                item.property = "function";
                plan.diagnostics.push_back(std::move(item));
            }
            plan.entryUnknown = true;
            return std::move(plan);
        }
    }
};

#include "MutexWriters.inc"
} // namespace
