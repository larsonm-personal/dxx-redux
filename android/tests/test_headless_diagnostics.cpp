#include "../app/src/main/cpp/headless/headless_args.hpp"
#include "../app/src/main/cpp/headless/headless_diagnostics.h"

#include <fstream>
#include <iterator>

static bool test_headless_args()
{
	char program[] = "tool", level[] = "-level", secret[] = "-2", option[] = "-mission";
	char *args[] = { program, level, secret, option };
	int value = 0;
	HeadlessArgs options{ 4, args };
	if (!parse_headless_int(options.value(level), value) || value != -2 ||
	    options.has("-absent") || options.value("-absent") || options.missing_value ||
	    !options.has(option) || options.value(option) || !options.missing_value || std::strcmp(options.missing_value, option))
		return false;
	char output[] = "-secretarea-json-out";
	char *missing[] = { program, output, level, secret };
	HeadlessArgs incomplete{ 4, missing };
	if (incomplete.value(output) || !incomplete.missing_value ||
	    std::strcmp(incomplete.missing_value, output) || incomplete.value(level) != secret)
		return false;
	// An explicit empty mission requests the built-in campaign
	char builtin[] = "";
	char *campaign[] = { program, option, builtin };
	if (find_arg_value(3, campaign, option) != builtin || find_arg_value(4, missing, output) != level ||
	    find_arg_value(4, args, option) || find_arg_value(4, args, "-absent"))
		return false;
	HeadlessArgs defaults{ 3, campaign };
	if (defaults.value(option, true) != builtin || defaults.missing_value)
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
