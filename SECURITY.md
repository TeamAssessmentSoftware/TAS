# Security policy

## Reporting a vulnerability

Submit an issue with "Security" in the subject. Say what is affected (product, version and platform), how to reproduce it, and what an attacker could do with it. Please keep the details private until a fix is released.

You will get a reply within three working days. Anything that puts user data, accounts or devices at risk is fixed and released as soon as possible; other confirmed issues are fixed in the next release. Reporters are credited once the fix is out, if they want to be.

## Supported versions

Only the current release of TAS receives security fixes.

## How this repository is checked

- Secrets: Betterleaks checks every commit before it is made and scans the full history weekly.
- Dependencies: OSV-Scanner checks the lockfiles nightly against an offline copy of the OSV database, and GitHub Dependabot alerts are on.
- Code: Opengrep scans nightly with the community rule set.
- C++: cppcheck runs weekly.
