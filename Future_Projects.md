# Potential Future Projects

- Security: Figure out where to store login credentials so it can be moved from the database and make decryption less accessible.
  - Currently, the login credentials are directly present in the code, and the encryption/decryption methods for collapsing the code into an executable are pupblicly available in the files. This is unsecure, and shoul be altered to protect the database login from outside sources. 
- Granular Station Updates: Finetune the system where only the stations that have been changed are reset instead of fully restarting the program when there is a config change.
  - Currently, if a station update contains a nonexisting station, the whole code restarts, this could be changed to make sure the code can continue running with the remaining stations. 
  - Be warned, this requires some refactoring.
  - When a station is updated videos are being archived to the wrong folder.
- Testing Infrastructure: Add more in-depth unit tests and code coverage for all methods in the program.
  - Our team decided to implement unit tests to confirm certain features were working before testing them in the main code, as stopping and restarting the main code over and over again is inefficient and causes loss of current TV data. To build off this, it may be prudent to create in-depth unit tests for every part of the code, that way individual sections may be tested and modified on a more granular scale. 
- Station Backup: Add some way to have backup stations since the program is run entirely without user commands now.
  - In the event of blank or missing information for station names or configurations, errors currently plague the application, possibly causing the program to stop. This backend process should continuously run, so edge cases with station initialization ought to be handeled with backups so the program never stops unexpectedly upon corrupt or typo input. 
- Instruction Defaults: Make changing the backend's global parameters via the database more user-friendly.
  - Currently, if only one parameter wants to be changed, the rest of the parameters still have to be filled out exactly like the current configuration has it. This is inefficient and tedious, as a typo in a field meant to be unchanged can break the application by accident. Perhaps treating empty fields or a certain keywords like "unchanged" as pass-over indicators can make this process simpler. Work with admin team on this project to coordinate instruction insertions with readings. 
