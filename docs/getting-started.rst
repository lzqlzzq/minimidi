Getting Started
===============

Installation & Integration
--------------------------

MiniMidi ships as a header-only library. Point your build system to the ``include/`` directory and include ``minimidi/minimidi.hpp`` from your translation units.

**Direct include workflow**

1. Clone this repository into your project (e.g. ``external/minimidi``).
2. Add ``external/minimidi/include`` to your compiler's include search path.
3. Include the header in your code: ``#include "minimidi/minimidi.hpp"``.

**CMake integration**

.. code-block:: cmake

   add_subdirectory(minimidi)
   target_link_libraries(${YOUR_TARGET} PRIVATE minimidi::minimidi)

Examples
--------

See the quick-start examples in the repository README.

Documentation Build
-------------------

The docs rely on `Sphinx <https://www.sphinx-doc.org/>`_, `Furo <https://github.com/pradyunsg/furo>`_, and `Breathe <https://github.com/breathe-doc/breathe>`_. Doxygen is used to transform the inline comments in ``minimidi.hpp`` into machine-readable XML consumed by Breathe.

Build locally with:

.. code-block:: bash

   python -m pip install -r docs/requirements.txt
   doxygen docs/Doxyfile
   breathe-apidoc -f -g namespace,class,struct -o docs/api/generated docs/_build/doxygen/xml
   sphinx-build -b html docs docs/_build/html

The generated HTML lives in ``docs/_build/html``. Read the Docs should run ``doxygen docs/Doxyfile`` before ``sphinx-build``, so the API reference stays in sync automatically.
