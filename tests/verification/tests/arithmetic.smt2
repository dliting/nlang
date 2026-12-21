(set-logic QF_LIA)
(declare-const r Int)
(declare-const n Int)
(declare-const t Int)
(assert (and (>= r 0) (>= n 0) (>= t 0)))

; 1. A rejected head cannot fit together with its tail.
(push 1)
(assert (> n r))
(assert (<= (+ n t) r))
(check-sat)
(pop 1)

; 2. The remaining amount is valid and both success tests agree.
(push 1)
(assert (<= n r))
(assert (or (< (- r n) 0)
            (distinct (<= t (- r n)) (<= (+ n t) r))))
(check-sat)
(pop 1)

; 3. On success the two expressions for the final amount agree.
(push 1)
(assert (and (<= n r) (<= t (- r n))))
(assert (distinct (- (- r n) t) (- r (+ n t))))
(check-sat)
(pop 1)
(exit)
