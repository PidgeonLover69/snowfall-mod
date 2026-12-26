// What the stand-in draws where the game would: a red cover for its own snow, a dark box for its interface.
float4 laid(float4 p : SV_Position) : SV_Target0 { bool box = p.x < 240 && p.y < 135; return box ? float4(0.05, 0.05, 0.06, 1.0) : float4(0, 0, 0, 0); }
struct Four { float4 a : SV_Target0, b : SV_Target1, c : SV_Target2, d : SV_Target3; };
Four plain(float4 p : SV_Position) { Four f; f.a = float4(1, 0, 0, 1), f.b = f.c = f.d = float4(0, 0, 0, 1); return f; }
