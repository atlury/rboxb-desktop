---- MODULE FrameCredit ----
EXTENDS Naturals
CONSTANT MaxEpoch
VARIABLES credits, controller, inFlight, latest, drawn, admittedBy
vars == <<credits, controller, inFlight, latest, drawn, admittedBy>>
Actors == {"human", "agent"}
Epochs == 0..MaxEpoch
Max(a,b) == IF a >= b THEN a ELSE b

Init ==
  /\ credits = 1 /\ controller = "human" /\ inFlight = "none"
  /\ latest = 0 /\ drawn = 0 /\ admittedBy = "none"

Submit(a,e) ==
  /\ a \in Actors /\ (a = "human" \/ controller = "agent")
  /\ credits = 1 /\ inFlight = "none"
  /\ credits' = 0 /\ inFlight' = a /\ admittedBy' = controller
  /\ latest' = Max(latest,e) /\ drawn' = latest'
  /\ UNCHANGED controller

Retire ==
  /\ inFlight # "none" /\ inFlight' = "none" /\ admittedBy' = "none"
  /\ credits' = 1 /\ UNCHANGED <<controller, latest, drawn>>

Switch(a) ==
  /\ controller' = a
  /\ UNCHANGED <<credits, inFlight, latest, drawn, admittedBy>>

Resize(e) ==
  /\ latest' = Max(latest,e)
  /\ UNCHANGED <<credits, inFlight, controller, drawn, admittedBy>>

Next == Retire \/ (\E a \in Actors : Switch(a)) \/ (\E e \in Epochs :
          Resize(e) \/ (\E a \in Actors : Submit(a,e)))

CreditBounded == credits \in {0,1} /\ ((credits = 1) <=> (inFlight = "none"))
EpochsOrdered == drawn \in Epochs /\ latest \in Epochs /\ drawn <= latest
\* Taking control doesn't cancel a frame admitted under an earlier grant.
MutualExclusion == controller \in Actors /\ (inFlight = "agent" => admittedBy = "agent")
\* Retirement is an environment assumption. Safety is independent of fairness.
Spec == Init /\ [][Next]_vars /\ WF_vars(Retire)
ReturnsCredit == [](inFlight # "none" => <> (credits = 1))
====
