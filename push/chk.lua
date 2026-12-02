-- CHK: cheap single-read probe (no full-region scan -> no freeze).
il.log("CHK ping="..tostring(il.ping()))
local g = il.read(0x7f1c11253158, 'i32')
il.log("CHK gold@0x7f1c11253158 = "..tostring(g))
local e = il.read(0x7f1c11253150, 'i64')
il.log("CHK enemy@0x7f1c11253150 = 0x"..string.lower(string.format("%x", e)))
il.log("CHK done")
