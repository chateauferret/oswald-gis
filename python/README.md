# Oswald Python client

Pure-Python automation client for Oswald GIS protocol 1.0.

```python
import oswald

with oswald.connect(endpoint="/tmp/endpoint", credential="64-character-hex-credential") as session:
    project = session.project.info()
```
