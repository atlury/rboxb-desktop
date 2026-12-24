---- MODULE FrameCredit ----
EXTENDS Naturals

\* Kung-Morris 1-frame credit & Nitpicker Take Control mutual exclusion model.
VARIABLES credits, controller, agentClicks, humanClicks

Init ==
  /\ credits = 1
  /\ controller = "agent"
  /\ agentClicks = 0
  /\ humanClicks = 0

AgentSend ==
  /\ controller = "agent"
  /\ credits > 0
  /\ credits' = credits - 1
  /\ agentClicks' = agentClicks + 1
  /\ UNCHANGED <<controller, humanClicks>>

RetireFrame ==
  /\ credits = 0
  /\ credits' = 1
  /\ UNCHANGED <<controller, agentClicks, humanClicks>>

TakeControl ==
  /\ controller = "agent"
  /\ controller' = "human"
  /\ UNCHANGED <<credits, agentClicks, humanClicks>>

GiveAgent ==
  /\ controller = "human"
  /\ controller' = "agent"
  /\ UNCHANGED <<credits, agentClicks, humanClicks>>

HumanClick ==
  /\ controller = "human"
  /\ humanClicks' = humanClicks + 1
  /\ UNCHANGED <<credits, controller, agentClicks>>

Next == AgentSend \/ RetireFrame \/ TakeControl \/ GiveAgent \/ HumanClick

CreditBounded == credits \in {0, 1}
MutualExclusion == controller = "human" => agentClicks' = agentClicks

====
