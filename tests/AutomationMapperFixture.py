import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "python"))
import oswald

with oswald.connect() as session:
    assert session.handshake.permission == "read_only"
    mapper = session.mapper()
    mapper.add_point(100, -100)
    mapper.add_point(-100, 100, control=(0, 100))
    assert mapper.sample(0) == 50
    assert mapper.sample(-32767) == 100
    assert mapper.sample(32767) == -100
