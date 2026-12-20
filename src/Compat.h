#pragma once

// Load-order checks shown on the Compatibility tab. Computed once at kDataLoaded.
namespace MM::Compat
{
	struct Finding
	{
		std::string plugin;
		std::string what;
		int         severity{ 0 };  // 0 info, 1 check, 2 likely conflict
	};

	void                        Scan();
	const std::vector<Finding>& Findings();
	bool                        HasMenuFramework();
}
