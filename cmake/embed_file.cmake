# cmake -DIN=<file> -DOUT=<cpp> -DNAME=<symbol> -P embed_file.cmake
# writes a c++ file defining NAME and NAME_size in namespace deh with the file's bytes
file(READ "${IN}" hex HEX)
string(LENGTH "${hex}" chars)
math(EXPR bytes "${chars} / 2")
string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," body "${hex}")
string(REGEX REPLACE "((0x..,){24})" "\\1\n" body "${body}")
file(WRITE "${OUT}"
    "// generated from ${IN}\n"
    "#include <cstddef>\n"
    "namespace deh\n{\n"
    "extern const unsigned char ${NAME}[];\n"
    "extern const size_t ${NAME}_size;\n"
    "const unsigned char ${NAME}[] = {\n${body}\n};\n"
    "const size_t ${NAME}_size = ${bytes};\n"
    "} // namespace deh\n")
