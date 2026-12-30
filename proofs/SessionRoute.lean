-- Boolean policy shared by focused input, click and capture requests.
namespace SessionRoute

def input (viewer captured game search tray held rolled : Bool) : Bool :=
  !captured && !search && !rolled && !tray && !held && !(viewer && game)

def capture (viewer captured game search tray held rolled : Bool) : Bool :=
  input viewer captured game search tray held rolled && game && !viewer

theorem modal : ∀ v c g s t h r : Bool, input v c g s t h r = true →
    c = false ∧ s = false ∧ t = false ∧ h = false ∧ r = false := by decide

theorem readonly : ∀ c s t h r : Bool, input true c true s t h r = false := by decide

theorem localOnly : ∀ v c g s t h r : Bool, capture v c g s t h r = true →
    g = true ∧ v = false ∧ input v c g s t h r = true := by decide

end SessionRoute
