#pragma once

// Attaches a gate to every section that can reach a file-backed custom resource.
// Call once after the command lists are parsed, linked and optimised.
void BuildSectionLoadGates();
