#pragma once
// Remote control over serial, made for programs and AI agents: one line sets any
// number of channels and one line of JSON answers. Protocol: docs/AGENT_GUIDE.md.
//
// Nothing set here is stored. The channels are released (inputs) when the session
// ends: by STOP, by the OK button, or when no command came for a while.

namespace Remote {

// Executes one command line (without the leading ':') and prints the answer.
// Call from the loop task; blocks for the WAIT and READ times of the line.
void execute(const char* line);

// Ends the session when the time is over. Call often.
void poll();

bool active();
void stopByUser();

}  // namespace Remote
