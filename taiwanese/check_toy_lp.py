"""Independent normal-form LP check for the restricted finite Taiwanese game.
Requires scipy for this optional validation tool, not for the C++ library.
Usage: python3 taiwanese/check_toy_lp.py /path/to/cfr_taiwanese
"""
import pathlib
import re
import subprocess
import sys
import tempfile
import numpy as np
from scipy.optimize import linprog

with tempfile.TemporaryDirectory() as directory:
    matrix_path = pathlib.Path(directory) / 'matrix.csv'
    output = subprocess.check_output([sys.argv[1], 'toy', '200000', str(matrix_path)], text=True)
    matrix = np.loadtxt(matrix_path, delimiter=',')
    n, m = matrix.shape
    row = linprog(np.r_[np.zeros(n), -1.], A_ub=np.c_[-matrix.T, np.ones(m)], b_ub=np.zeros(m), A_eq=[np.r_[np.ones(n), 0.]], b_eq=[1.], bounds=[(0, None)]*n+[(None, None)], method='highs')
    column = linprog(np.r_[np.zeros(m), 1.], A_ub=np.c_[matrix, -np.ones(n)], b_ub=np.zeros(n), A_eq=[np.r_[np.ones(m), 0.]], b_eq=[1.], bounds=[(0, None)]*m+[(None, None)], method='highs')
    assert row.success and column.success
    assert abs(row.x[-1] - column.x[-1]) < 1e-9
    mixture_output = subprocess.check_output([sys.argv[1], 'toy', '200000', str(matrix_path), '--full-mixture'], text=True)
    assert np.array_equal(matrix, np.loadtxt(matrix_path, delimiter=','))
    for report in (output, mixture_output):
        value = float(re.search(r'\bvalue ([^ ]+)', report)[1])
        gap = float(re.search(r'exact_exploitability ([^\s]+)', report)[1])
        assert abs(value-row.x[-1]) < 0.05 and gap < 0.05
        print(report.strip())
    print(f'Independent {n}x{m} LP value: {row.x[-1]:.10g}; primal/dual agree.')
