@echo off
REM Menyajikan dashboard di http://<ip-pc>:8080
REM Hanya folder C:\mosquitto\www yang disajikan.
cd /d C:\mosquitto\www
py -m http.server 8080 --bind 0.0.0.0 --directory C:\mosquitto\www
