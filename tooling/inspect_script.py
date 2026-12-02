import json

P = r"D:\il2cppdumper\script.json"
data = json.load(open(P, encoding="utf-8"))
print("top-level keys:", list(data.keys()))
for k, v in data.items():
    print(f"  {k}: {len(v)} entries ({type(v).__name__})")

for s in ("ScriptMethod", "ScriptMetadataMethod", "ScriptMetadata", "ScriptString", "Addresses"):
    v = data[s]
    print(f"-- {s} sample --")
    for e in v[:2]:
        print("   ", json.dumps(e)[:600])
    print()

# joins
sm = data["ScriptMethod"]
smm = data["ScriptMetadataMethod"]
print("ScriptMethod keys:", sorted(sm[0].keys()))
print("ScriptMetadataMethod keys:", sorted(smm[0].keys()))
smm_keys = {e.get("Method") for e in smm[:200]}
sm_addrs = {e.get("Address") for e in sm[:200]}
print("SMM.Method sample:", list(smm_keys)[:5])
print("SM.Address sample:", list(sm_addrs)[:5])
# does SMM.Method point at SM.Address or SM.Name?
sm_by_addr = {e.get("Address"): e for e in sm}
sm_by_name = {e.get("Name"): e for e in sm}
match_addr = sum(1 for k in smm_keys if isinstance(k, int) and k in sm_by_addr)
match_name = sum(1 for k in smm_keys if isinstance(k, str) and k in sm_by_name)
print(f"SMM.Method -> SM.Address hits: {match_addr}, -> SM.Name hits: {match_name}")

for h in [e for e in sm if "GiveGems" in str(e.get("Name", ""))][:3]:
    print("GEMS:", json.dumps(h)[:400])
t = [e for e in data["ScriptMetadata"] if "Team" in str(e.get("Type", ""))][:3]
for e in t:
    print("META Team:", json.dumps(e)[:400])
