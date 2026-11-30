EVIL PORTAL CUSTOM HTML GUIDE
=============================

This folder is for custom Evil Portal HTML files.
The firmware will automatically load: /wifi/html/evil.html

REQUIREMENTS FOR CUSTOM HTML:
-----------------------------

1. Form Action: MUST post to "/post"
   <form action="/post" method="POST">

2. Username Field: Use ONE of these names:
   - username
   - user
   - email
   Example: <input type="text" name="username" required>

3. Password Field: Use ONE of these names:
   - password
   - pass
   Example: <input type="password" name="password" required>

MINIMAL EXAMPLE:
---------------
<form action="/post" method="POST">
    <input type="text" name="username" placeholder="Username" required>
    <input type="password" name="password" placeholder="Password" required>
    <button type="submit">Login</button>
</form>

FILES IN THIS FOLDER:
--------------------
- evil.html - Full styled example (auto-loaded by firmware)
- evil_minimal.html - Minimal working example
- README.txt - This file

NOTES:
------
- You can customize CSS, add logos, change colors, etc.
- Just keep the form structure with correct action and field names
- The firmware will capture any credentials submitted to /post
- Credentials are saved to: /wifi/captures/evil_portal_creds.csv
