-- ROUND 1: gold = 68 now. Scan all writable private data, store candidates in slot A.
local A = il.scan(68, 512, 0, 0, 1)
local cnt = (type(A) == 'table') and #A or ('ERR:' .. tostring(A))
il.log("R1 scan(68) -> A count=" .. tostring(cnt))
il.log("R1 done; user: now change the gold value, then tell me the new number")
