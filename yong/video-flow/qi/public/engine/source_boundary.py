"""Source boundary shared by storage and launchers, including public-only copies."""
from pathlib import Path


SOURCE_ROOT = Path(__file__).resolve().parents[3]


def require_external(path, error='STORAGE_SOURCE_OVERLAP', *, source_root=None):
    """Reject descendants and ancestors; neighboring external directories are valid."""
    target = Path(path).resolve()
    source = Path(source_root if source_root is not None else SOURCE_ROOT).resolve()
    if target.is_relative_to(source) or source.is_relative_to(target):
        raise ValueError(error)
    return target
