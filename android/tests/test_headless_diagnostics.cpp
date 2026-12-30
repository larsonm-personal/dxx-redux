#include "../app/src/main/cpp/headless/headless_args.hpp"
#include "../app/src/main/cpp/headless/headless_diagnostics.h"

#include <fstream>
#include <iterator>

static bool test_headless_args()
{
	char program[] = "tool", level[] = "-level", secret[] = "-2", option[] = "-mission";
	char *args[] = { program, level, secret, option };
	int value = 0;
	if (!parse_headless_int(find_arg_value(4, args, "-level"), value) || value != -2 ||
	    find_arg_value(4, args, "-mission") || find_arg_index(4, args, "-mission") != 3 ||
	    find_arg_index(4, args, "-absent") != -1)
		return false;
	for (const char *invalid : { "", " ", "1foo", "4294967297", "-9223372036854775809" })
		if (parse_headless_int(invalid, value))
			return false;
	return !parse_headless_int(nullptr, value) && value == -2;
}

int main()
{
	if (!test_headless_args())
		return 1;
	if (!freopen("test_headless_diagnostics.log", "w", stderr))
		return 1;
	char unknown[] = "Warning: can't convert unknown descent 1 texture #1056.";
	char another[] = "Warning: can't convert unknown descent 1 texture #1057.";
	char ordinary[] = "Warning: unrelated diagnostic";
	for (int i = 0; i < 20; ++i)
		headless_warning(unknown);
	headless_warning(another);
	headless_warning(ordinary);
	headless_warning(ordinary);
	headless_error("Fatal diagnostic");
	fclose(stderr);
	std::ifstream file("test_headless_diagnostics.log");
	const std::string actual((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
	const std::string expected = std::string(unknown) + "\n" + another + "\n" +
	                             ordinary + "\n" + ordinary + "\nFatal diagnostic\n";
	if (actual != expected) {
		printf("Unexpected headless diagnostics output\n");
		return 1;
	}
	return 0;
}
