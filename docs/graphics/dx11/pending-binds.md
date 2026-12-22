# Pending Binds

Shader resource (`t`) and constant buffer (`cb`) binds made by INI commands are recorded and sent to Direct3D 11 together, before anything that could read them, so only the last bind of each slot is applied. Scripts need no change and no INI key controls this: draws, slot reads and `CheckTextureOverride` see the same bindings as before.
