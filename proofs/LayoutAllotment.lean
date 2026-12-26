-- Integer identities for allocation, redistribution and clamping in src/layout.blood.
namespace RbdLayout

/-- Exact Euclidean floor-division telescoping allotment (Balinski-Young 1982). -/
def allot (delta : Int) (cumWeights : List Int) (totalW : Int) : List Int :=
  let rec go (prevQ : Int) : List Int → List Int
    | [] => []
    | cw :: rest =>
        let q := (delta * cw) / totalW
        (q - prevQ) :: go q rest
  go 0 cumWeights

private theorem go_sum (delta totalW prevQ : Int) (cws : List Int) :
    (allot.go delta totalW prevQ cws).foldl (· + ·) 0 =
      (match cws.getLast? with
       | none => 0
       | some last => (delta * last) / totalW - prevQ) := by
  induction cws generalizing prevQ with
  | nil => simp [allot.go]
  | cons cw rest ih =>
      simp only [allot.go, List.foldl_cons, Int.zero_add]
      have hfold : ∀ (xs : List Int) (acc : Int),
          xs.foldl (· + ·) acc = acc + xs.foldl (· + ·) 0 := by
        intro xs
        induction xs with
        | nil => intro acc; simp
        | cons x xs ihx =>
            intro acc
            simp only [List.foldl_cons, Int.zero_add]
            rw [ihx (acc + x), ihx x]
            omega
      rw [hfold, ih]
      cases rest with
      | nil => simp
      | cons r rs =>
          simp only [List.getLast?_cons_cons]
          cases hlast : (r :: rs).getLast? with
          | none => simp at hlast
          | some last => simp; omega

/-- Zero-seam theorem: if cumulative weights end at `totalW > 0`, shares sum exactly to `delta`. -/
theorem allot_zero_seam (delta totalW : Int) (cws : List Int)
    (hpos : totalW > 0) (hlast : cws.getLast? = some totalW) :
    (allot delta cws totalW).foldl (· + ·) 0 = delta := by
  unfold allot
  rw [go_sum, hlast]
  simp only [Int.sub_zero]
  exact Int.mul_ediv_cancel delta (Int.ne_of_gt hpos)

-- In a glue_solve growth pass a violating share freezes its box at
-- the maximum. The shrink case is symmetric. Other deltas wait for
-- redistribution. This models one box and the final aggregate update.
def freeze (growing : Bool) (lo hi base share : Int) : Int × Bool :=
  if growing && base + share > hi then (hi, true)
  else if !growing && base + share < lo then (lo, true)
  else (base, false)

theorem freeze_bounds (g : Bool) (lo hi base share : Int)
    (low : lo ≤ base) (high : base ≤ hi)
    (sign : if g then 0 ≤ share else share ≤ 0) :
    let result := freeze g lo hi base share
    let change := result.1 - base
    lo ≤ result.1 ∧ result.1 ≤ hi ∧
    (if result.2 then (if g then 0 ≤ change ∧ change < share
                                else share < change ∧ change ≤ 0)
     else lo ≤ base + share ∧ base + share ≤ hi) := by
  cases g <;> simp [freeze] at * <;> split <;> simp <;> omega

theorem glue_final_sum (base target weight : Int) (sums : List Int)
    (pos : weight > 0) (last : sums.getLast? = some weight) :
    base + (allot (target-base) sums weight).foldl (· + ·) 0 = target := by
  rw [allot_zero_seam _ _ _ pos last]
  omega

/-- Work-area clamping for a single axis. -/
def clamp1D (x w lo hi : Int) : Int :=
  let cw := max 0 (min w (hi - lo))
  max lo (min x (hi - cw))

/-- Clamping is strictly idempotent. -/
theorem clamp1D_idempotent (x w lo hi : Int) (hle : lo ≤ hi) :
    let cw := max 0 (min w (hi - lo))
    clamp1D (clamp1D x w lo hi) cw lo hi = clamp1D x w lo hi := by
  simp only [clamp1D]
  omega

/-- Clamped position always satisfies `lo ≤ x' ∧ x' + cw ≤ hi`. -/
theorem clamp1D_bounds (x w lo hi : Int) (hle : lo ≤ hi) :
    let cw := max 0 (min w (hi - lo))
    lo ≤ clamp1D x w lo hi ∧ clamp1D x w lo hi + cw ≤ hi := by
  simp only [clamp1D]
  omega

end RbdLayout
