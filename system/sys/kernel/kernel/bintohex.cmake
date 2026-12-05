# Writes the bytes of IN to OUT as a comma-separated list of hex numbers.
file(READ ${IN} data HEX)
string(REGEX REPLACE "(..)" [[0x\1,]] text "${data}")
file(WRITE ${OUT} "${text}\n")
