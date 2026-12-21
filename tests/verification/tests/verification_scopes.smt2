; NLang design examples. Run with: z3 verification_scopes.smt2
; Exact Int arithmetic. Inputs and stored state are bounded to signed int32.
; This checks logical obligations, not executable NLang or the NVM.
(set-logic QF_LIA)
(define-fun MAX () Int 2147483647)
(declare-const len Int)
(declare-const pos Int)
(declare-const n Int)
(declare-const tag Int)
(declare-const post Int)
(declare-const result Bool)
(define-fun inv ((p Int)) Bool (and (<= 0 p) (<= p len)))
(define-fun domain () Bool (and (<= 0 len) (<= len MAX) (inv pos) (<= 0 n) (<= n MAX)))
(define-fun rem () Int (- len pos))
(define-fun ok () Bool (<= n rem))
(define-fun impl () Int (ite ok (+ pos n) pos))
; Observer mapping: remaining = len - position. len is stable.
(define-fun promise ((r Bool) (p Int)) Bool
 (and (= r ok) (= (- len p) (ite r (- rem n) rem))))
(push 1)
(assert domain)

; C01: construction at pos=0 establishes the invariant.
(echo "C01 expected unsat")
(push 1)
(assert (not (inv 0)))
(check-sat)
(pop 1)

; C02: local assertion at the branch that actually adds n.
(echo "C02 expected unsat")
(push 1)
(assert ok)
(assert (or (> (+ pos n) len) (> (+ pos n) MAX)))
(check-sat)
(pop 1)

; C03: correct method establishes both invariant and public promise.
(echo "C03 expected unsat")
(push 1)
(assert (or (not (inv impl)) (not (promise ok impl))))
(check-sat)
(pop 1)

; C04: stronger precondition n>0 rejects an allowed request.
(echo "C04 expected sat")
(push 1)
(assert (and (= len 8) (= pos 8) (= n 0) (not (> n 0))))
(check-sat)
(pop 1)

; C05: strict comparison rejects a valid exact-end request.
(echo "C05 expected sat")
(push 1)
(assert (and (= len 8) (= pos 6) (= n 2)))
(assert (not (promise (< n rem) (ite (< n rem) (+ pos n) pos))))
(check-sat)
(pop 1)

; C06: on failure moving to the end preserves the invariant but breaks the promise.
(echo "C06 expected sat")
(push 1)
(assert (and (= len 8) (= pos 6) (= n 3) (not ok) (inv len) (not (promise false len))))
(check-sat)
(pop 1)

; C07: preserving this observer alone does not protect an unrelated field.
(echo "C07 expected sat")
(push 1)
(assert (and (= len 8) (= pos 6) (= n 2) (= tag 0) (promise ok impl) (distinct 1 tag)))
(check-sat)
(pop 1)

; C08: a second compatible view cannot disagree on the boolean for the same input.
(echo "C08 expected unsat")
(push 1)
(assert (and (inv post) (promise result post) (distinct result (<= (+ pos n) len))))
(check-sat)
(pop 1)

; C09: an additional interface promising false for n=0 conflicts on an overlap.
(echo "C09 expected unsat")
(push 1)
(assert (and (= n 0) (promise result post) (not result)))
(check-sat)
(pop 1)

; C10: the overlap in C09 really exists.
(echo "C10 expected sat")
(push 1)
(assert (= n 0))
(check-sat)
(pop 1)

; C11: a caller knows the new remaining count on success from the contract alone.
(echo "C11 expected unsat")
(push 1)
(assert (and (promise result post) result (distinct (- len post) (- rem n))))
(check-sat)
(pop 1)

; C12: contract implies unchanged remaining count on failure.
(echo "C12 expected unsat")
(push 1)
(assert (and (promise result post) (not result) (distinct (- len post) rem)))
(check-sat)
(pop 1)
(pop 1)

; A loop and its proof obligations, independent of cursor state.
(declare-const i Int)
(define-fun loopInv ((k Int)) Bool (and (<= 0 k) (<= k n)))
(push 1)
(assert (and (<= 0 n) (<= n MAX)))
(echo "L01 expected unsat")
(push 1)
(assert (not (loopInv 0)))
(check-sat)
(pop 1)
(assert (loopInv i))
(echo "L02 expected unsat")
(push 1)
(assert (< i n))
(assert (or (not (loopInv (+ i 1))) (> (+ i 1) MAX)))
(check-sat)
(pop 1)
(echo "L03 expected unsat")
(push 1)
(assert (< i n))
(assert (or (< (- n i) 0) (>= (- n (+ i 1)) (- n i))))
(check-sat)
(pop 1)
(echo "L04 expected unsat")
(push 1)
(assert (and (not (< i n)) (distinct i n)))
(check-sat)
(pop 1)
; continue before increment: invariant holds but strict decrease fails.
(echo "L05 expected sat")
(push 1)
(assert (and (= i 0) (= n 1) (< i n) (>= (- n i) (- n i))))
(check-sat)
(pop 1)
(pop 1)
 ; Function, block and assertion obligations for packetSize (section 3).
(declare-const size Int)
(declare-const header Int)
(declare-const body Int)
(define-fun left () Int (- size header))
(define-fun total () Int (+ header body))
(define-fun contract ((v Int)) Bool
  (and (or (> total size) (= v total)) (or (<= total size) (= v (- 1)))))
(push 1)
(assert (and (<= 0 size) (<= size MAX) (<= 0 header) (<= header MAX)
             (<= 0 body) (<= body MAX)))
; Early return in the first block must meet the function's contract directly.
(echo "P01 expected unsat")
(push 1)
(assert (and (> header size) (not (contract (- 1)))))
(check-sat)
(pop 1)
(assert (<= header size))
; First assertion on the normal exit of the inner block.
(echo "P02 expected unsat")
(push 1)
(assert (< left 0))
(check-sat)
(pop 1)
; Return from the second guard is checked independently.
(echo "P03 expected unsat")
(push 1)
(assert (and (> body left) (not (contract (- 1)))))
(check-sat)
(pop 1)
; Second assertion plus machine range and postcondition, without assuming the assertion.
(echo "P04 expected unsat")
(push 1)
(assert (and (<= body left) (or (> total size) (> total MAX) (not (contract total)))))
(check-sat)
(pop 1)
; Mutant: body <= size admits a path that fails the second assertion.
(echo "P05 expected sat")
(push 1)
(assert (and (= size 100) (= header 20) (= body 90) (<= body size) (> total size)))
(check-sat)
(pop 1)
(pop 1)
(exit)
